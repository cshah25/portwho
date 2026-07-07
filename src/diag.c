#define _GNU_SOURCE
#include "portwho/diag.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <dirent.h>
#include <pwd.h>

#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>

#include <linux/netlink.h>
#include <linux/tcp.h>
#include <linux/sock_diag.h>
#include <linux/inet_diag.h>
#include <linux/rtnetlink.h>

static int g_used_fallback;

int diag_used_fallback(void) { return g_used_fallback; }

/* ------------------------------------------------------------------ */
/* netlink sock_diag                                                   */
/* ------------------------------------------------------------------ */

/* Send one INET_DIAG dump request for (family, protocol). */
static int diag_send_request(int fd, int family, int protocol)
{
    struct sockaddr_nl nladdr = { .nl_family = AF_NETLINK };
    struct {
        struct nlmsghdr nlh;
        struct inet_diag_req_v2 req;
    } msg;

    memset(&msg, 0, sizeof(msg));
    msg.nlh.nlmsg_len   = sizeof(msg);
    msg.nlh.nlmsg_type  = SOCK_DIAG_BY_FAMILY;
    msg.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    msg.nlh.nlmsg_seq   = (unsigned)protocol << 8 | (unsigned)family;

    msg.req.sdiag_family   = (uint8_t)family;
    msg.req.sdiag_protocol = (uint8_t)protocol;
    /* All states for TCP; for UDP the field is ignored but harmless. */
    msg.req.idiag_states   = 0xffffffffu;
    /* Ask for the tcp_info extension (byte counters, rtt, retransmits). */
    msg.req.idiag_ext      = (1u << (INET_DIAG_INFO - 1));

    struct iovec iov = { &msg, sizeof(msg) };
    struct msghdr m  = {
        .msg_name = &nladdr, .msg_namelen = sizeof(nladdr),
        .msg_iov = &iov, .msg_iovlen = 1,
    };
    return sendmsg(fd, &m, 0) < 0 ? -1 : 0;
}

/* Extract tcp_info fields from the attributes trailing an inet_diag_msg. */
static void parse_info_attrs(const struct inet_diag_msg *dm, int rtalen,
                             conn_t *c)
{
    struct rtattr *attr = (struct rtattr *)(dm + 1);
    while (RTA_OK(attr, rtalen)) {
        if (attr->rta_type == INET_DIAG_INFO) {
            struct tcp_info ti;
            memset(&ti, 0, sizeof(ti));
            unsigned int len = RTA_PAYLOAD(attr);
            if (len > sizeof(ti))
                len = sizeof(ti);
            memcpy(&ti, RTA_DATA(attr), len);
            c->bytes_acked    = ti.tcpi_bytes_acked;
            c->bytes_received = ti.tcpi_bytes_received;
            c->rtt_us         = ti.tcpi_rtt;
            c->retrans        = ti.tcpi_total_retrans;
        }
        attr = RTA_NEXT(attr, rtalen);
    }
}

static void addr_from_diag(int family, const uint32_t *raw, char *out,
                           size_t outlen)
{
    if (family == AF_INET) {
        struct in_addr in;
        memcpy(&in, raw, sizeof(in));
        if (!inet_ntop(AF_INET, &in, out, outlen))
            snprintf(out, outlen, "?");
    } else {
        struct in6_addr in6;
        memcpy(&in6, raw, sizeof(in6));
        if (!inet_ntop(AF_INET6, &in6, out, outlen))
            snprintf(out, outlen, "?");
    }
}

/* Read all dump responses for one request into `out`. Returns count or -1. */
static int diag_recv(int fd, enum proto proto, conn_list_t *out)
{
    char buf[32768];
    int count = 0;

    for (;;) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            break;

        struct nlmsghdr *h = (struct nlmsghdr *)buf;
        for (; NLMSG_OK(h, (unsigned)n); h = NLMSG_NEXT(h, n)) {
            if (h->nlmsg_type == NLMSG_DONE)
                return count;
            if (h->nlmsg_type == NLMSG_ERROR)
                return -1;

            /* Defensive: never read an inet_diag_msg out of a message that is
             * too short to contain one (truncated/malformed netlink data). */
            if (h->nlmsg_len < NLMSG_LENGTH(sizeof(struct inet_diag_msg)))
                continue;

            const struct inet_diag_msg *dm = NLMSG_DATA(h);
            conn_t *c = conn_list_push(out);
            if (!c)
                return count;

            c->proto  = proto;
            c->family = dm->idiag_family;
            c->state  = dm->idiag_state;
            c->uid    = dm->idiag_uid;
            c->inode  = dm->idiag_inode;
            c->local_port = ntohs(dm->id.idiag_sport);
            c->rem_port   = ntohs(dm->id.idiag_dport);
            addr_from_diag(dm->idiag_family, dm->id.idiag_src,
                           c->local_ip, sizeof(c->local_ip));
            addr_from_diag(dm->idiag_family, dm->id.idiag_dst,
                           c->rem_ip, sizeof(c->rem_ip));
            c->pid = -1;
            strcpy(c->pname, "-");

            int rtalen = h->nlmsg_len - NLMSG_LENGTH(sizeof(*dm));
            if (rtalen > 0)
                parse_info_attrs(dm, rtalen, c);
            count++;
        }
    }
    return count;
}

static int diag_via_netlink(conn_list_t *out)
{
    int fd = socket(AF_NETLINK, SOCK_RAW, NETLINK_SOCK_DIAG);
    if (fd < 0)
        return -1;

    struct {
        int family, proto;
    } queries[] = {
        { AF_INET,  IPPROTO_TCP }, { AF_INET6, IPPROTO_TCP },
        { AF_INET,  IPPROTO_UDP }, { AF_INET6, IPPROTO_UDP },
    };

    int ok = 0;
    for (size_t i = 0; i < sizeof(queries) / sizeof(queries[0]); i++) {
        if (diag_send_request(fd, queries[i].family, queries[i].proto) < 0)
            continue;
        enum proto p = queries[i].proto == IPPROTO_TCP ? PROTO_TCP : PROTO_UDP;
        if (diag_recv(fd, p, out) >= 0)
            ok = 1;
    }
    close(fd);
    return ok ? 0 : -1;
}

/* ------------------------------------------------------------------ */
/* /proc/net fallback                                                  */
/* ------------------------------------------------------------------ */

static void parse_net_file(const char *path, enum proto proto,
                           conn_list_t *out)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char line[512];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return; }

    while (fgets(line, sizeof(line), f)) {
        char laddr[40], raddr[40];
        unsigned int lport, rport, st;
        unsigned long uid;
        unsigned long long inode;
        int m = sscanf(line,
            " %*d: %39[0-9A-Fa-f]:%x %39[0-9A-Fa-f]:%x %x %*x:%*x %*x:%*x %*x %lu %*d %llu",
            laddr, &lport, raddr, &rport, &st, &uid, &inode);
        if (m < 7)
            continue;
        conn_t *c = conn_list_push(out);
        if (!c)
            break;
        c->proto = proto;
        parse_hex_addr(laddr, &c->family, c->local_ip, sizeof(c->local_ip));
        parse_hex_addr(raddr, &c->family, c->rem_ip, sizeof(c->rem_ip));
        c->local_port = (uint16_t)lport;
        c->rem_port   = (uint16_t)rport;
        c->state      = (int)st;
        c->uid        = (uid_t)uid;
        c->inode      = inode;
        c->pid        = -1;
        strcpy(c->pname, "-");
    }
    fclose(f);
}

static void diag_via_proc(conn_list_t *out)
{
    parse_net_file("/proc/net/tcp",  PROTO_TCP, out);
    parse_net_file("/proc/net/tcp6", PROTO_TCP, out);
    parse_net_file("/proc/net/udp",  PROTO_UDP, out);
    parse_net_file("/proc/net/udp6", PROTO_UDP, out);
}

/* ------------------------------------------------------------------ */
/* inode -> pid attribution and user names                             */
/* ------------------------------------------------------------------ */

static uint64_t socket_inode_of(const char *linkpath)
{
    char target[128];
    ssize_t n = readlink(linkpath, target, sizeof(target) - 1);
    if (n < 0)
        return 0;
    target[n] = '\0';
    if (strncmp(target, "socket:[", 8) != 0)
        return 0;
    return (uint64_t)strtoull(target + 8, NULL, 10);
}

/* Replace control bytes with '?' so untrusted names (process comm, reverse-DNS
 * host) cannot inject terminal escape sequences when printed. */
static void sanitize_printable(char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s < 0x20 || (unsigned char)*s == 0x7f)
            *s = '?';
}

static void read_comm(pid_t pid, char *out, size_t outlen)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/comm", (int)pid);
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(out, outlen, "-"); return; }
    if (fgets(out, (int)outlen, f)) {
        size_t l = strlen(out);
        if (l && out[l - 1] == '\n')
            out[l - 1] = '\0';
        sanitize_printable(out);   /* comm is attacker-controllable */
    } else {
        snprintf(out, outlen, "-");
    }
    fclose(f);
}

static void attribute_pids(conn_list_t *out)
{
    DIR *proc = opendir("/proc");
    if (!proc)
        return;
    struct dirent *de;
    while ((de = readdir(proc))) {
        if (!isdigit((unsigned char)de->d_name[0]))
            continue;
        pid_t pid = (pid_t)atoi(de->d_name);
        char fdpath[96];
        snprintf(fdpath, sizeof(fdpath), "/proc/%d/fd", (int)pid);
        DIR *fdd = opendir(fdpath);
        if (!fdd)
            continue;
        char comm[64];
        int comm_loaded = 0;
        struct dirent *fde;
        while ((fde = readdir(fdd))) {
            if (!isdigit((unsigned char)fde->d_name[0]))
                continue;
            char link[416];
            snprintf(link, sizeof(link), "%s/%s", fdpath, fde->d_name);
            uint64_t ino = socket_inode_of(link);
            if (!ino)
                continue;
            for (size_t i = 0; i < out->len; i++) {
                if (out->items[i].inode != ino || out->items[i].pid != -1)
                    continue;
                if (!comm_loaded) {
                    read_comm(pid, comm, sizeof(comm));
                    comm_loaded = 1;
                }
                out->items[i].pid = pid;
                snprintf(out->items[i].pname, sizeof(out->items[i].pname),
                         "%s", comm);
            }
        }
        closedir(fdd);
    }
    closedir(proc);
}

static void fill_usernames(conn_list_t *out)
{
    for (size_t i = 0; i < out->len; i++) {
        conn_t *c = &out->items[i];
        struct passwd *pw = getpwuid(c->uid);
        if (pw && pw->pw_name)
            snprintf(c->user, sizeof(c->user), "%s", pw->pw_name);
        else
            snprintf(c->user, sizeof(c->user), "%u", (unsigned)c->uid);
    }
}

/* ------------------------------------------------------------------ */
/* reverse DNS (on demand)                                             */
/* ------------------------------------------------------------------ */

static int is_unspecified(const char *ip)
{
    return strcmp(ip, "0.0.0.0") == 0 || strcmp(ip, "::") == 0 || ip[0] == '\0';
}

/* Simple reverse-DNS cache so repeated refreshes don't re-hit the resolver and
 * resolved names persist. Stores negative results (empty host) too. */
struct dns_cache_ent {
    char ip[46];
    char host[128];
};
static struct dns_cache_ent *g_dns;
static size_t g_dns_len, g_dns_cap;

static const char *dns_cache_get(const char *ip, int *hit)
{
    for (size_t i = 0; i < g_dns_len; i++)
        if (strcmp(g_dns[i].ip, ip) == 0) {
            *hit = 1;
            return g_dns[i].host;
        }
    *hit = 0;
    return NULL;
}

static void dns_cache_put(const char *ip, const char *host)
{
    if (g_dns_len == g_dns_cap) {
        size_t nc = g_dns_cap ? g_dns_cap * 2 : 128;
        struct dns_cache_ent *n = realloc(g_dns, nc * sizeof(*n));
        if (!n)
            return;
        g_dns = n;
        g_dns_cap = nc;
    }
    snprintf(g_dns[g_dns_len].ip, sizeof(g_dns[g_dns_len].ip), "%s", ip);
    snprintf(g_dns[g_dns_len].host, sizeof(g_dns[g_dns_len].host), "%s",
             host ? host : "");
    g_dns_len++;
}

static void resolve_remotes(conn_list_t *out)
{
    for (size_t i = 0; i < out->len; i++) {
        conn_t *c = &out->items[i];
        c->rem_host[0] = '\0';
        if (is_unspecified(c->rem_ip) || c->rem_port == 0)
            continue;

        int hit;
        const char *cached = dns_cache_get(c->rem_ip, &hit);
        if (hit) {
            snprintf(c->rem_host, sizeof(c->rem_host), "%s", cached);
            continue;
        }

        struct sockaddr_storage ss;
        socklen_t sl;
        memset(&ss, 0, sizeof(ss));
        if (c->family == AF_INET) {
            struct sockaddr_in *sa = (struct sockaddr_in *)&ss;
            sa->sin_family = AF_INET;
            if (inet_pton(AF_INET, c->rem_ip, &sa->sin_addr) != 1)
                continue;
            sl = sizeof(*sa);
        } else {
            struct sockaddr_in6 *sa = (struct sockaddr_in6 *)&ss;
            sa->sin6_family = AF_INET6;
            if (inet_pton(AF_INET6, c->rem_ip, &sa->sin6_addr) != 1)
                continue;
            sl = sizeof(*sa);
        }
        char host[128];
        if (getnameinfo((struct sockaddr *)&ss, sl, host, sizeof(host),
                        NULL, 0, NI_NAMEREQD) == 0) {
            sanitize_printable(host);  /* a hostile PTR record is untrusted */
            snprintf(c->rem_host, sizeof(c->rem_host), "%s", host);
            dns_cache_put(c->rem_ip, host);
        } else {
            dns_cache_put(c->rem_ip, ""); /* negative cache */
        }
    }
}

void diag_cleanup(void)
{
    free(g_dns);
    g_dns = NULL;
    g_dns_len = g_dns_cap = 0;
}

/* ------------------------------------------------------------------ */

int diag_scan(conn_list_t *out, int resolve_dns)
{
    conn_list_clear(out);
    g_used_fallback = 0;

    if (diag_via_netlink(out) < 0 || out->len == 0) {
        conn_list_clear(out);
        diag_via_proc(out);
        g_used_fallback = 1;
    }

    attribute_pids(out);
    fill_usernames(out);
    if (resolve_dns)
        resolve_remotes(out);
    return 0;
}
