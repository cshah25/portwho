#define _GNU_SOURCE
#include "ui.h"
#include "portwho/model.h"
#include "portwho/diag.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <getopt.h>
#include <time.h>
#include <sys/socket.h>

static void usage(const char *prog)
{
    printf(
"portwho - live sockets, connections and per-connection throughput\n"
"\n"
"Usage: %s [options]\n"
"  -i, --interval MS   auto-refresh interval in ms (default 1500)\n"
"  -d, --dns           resolve remote addresses (reverse DNS) at startup\n"
"  -l, --listen        start filtered to LISTEN sockets only\n"
"  -h, --help          show this help\n"
"\n"
"Keys inside the TUI:\n"
"  up/down PgUp/PgDn Home/End  navigate\n"
"  s sort (cycle)   S reverse   /  text filter\n"
"  l listen-only    t proto (all/tcp/udp)   d reverse-DNS toggle\n"
"  k kill process   r refresh   q quit\n"
"\n"
"      --dump          print one snapshot to stdout and exit (no TUI)\n"
"      --json          print one snapshot as JSON and exit (no TUI)\n",
        prog);
}

static void rate_str(double bps, char *out, size_t n)
{
    if (bps < 1.0)              snprintf(out, n, "-");
    else if (bps < 1024.0)      snprintf(out, n, "%.0fB", bps);
    else if (bps < 1048576.0)   snprintf(out, n, "%.1fK", bps / 1024.0);
    else                        snprintf(out, n, "%.1fM", bps / 1048576.0);
}

/* Non-interactive one-shot: two samples ~1s apart to compute rates, then
 * print a plain-text table. Useful for scripting/piping and for verifying
 * the data pipeline without a tty. */
static int dump_once(int dns)
{
    conn_list_t a, b;
    conn_list_init(&a);
    conn_list_init(&b);
    diag_scan(&a, 0);
    struct timespec ts = { .tv_sec = 1, .tv_nsec = 0 };
    nanosleep(&ts, NULL);
    diag_scan(&b, dns);
    compute_rates(&b, &a, 1.0);
    conn_list_sort(&b, SORT_TXRATE, 1);

    printf("%s  %zu sockets\n",
           diag_used_fallback() ? "[/proc fallback]" : "[netlink]", b.len);
    printf("%-4s %-9s %-28s %-28s %8s %8s %7s %-16s %s\n",
           "PROT", "STATE", "LOCAL", "REMOTE", "RX/s", "TX/s",
           "PID", "PROCESS", "USER");
    for (size_t i = 0; i < b.len; i++) {
        conn_t *c = &b.items[i];
        char le[160], re[160], rx[12], tx[12];
        const char *rhost = c->rem_host[0] ? c->rem_host : c->rem_ip;
        if (c->family == AF_INET6)
            snprintf(le, sizeof(le), "[%s]:%u", c->local_ip, c->local_port);
        else
            snprintf(le, sizeof(le), "%s:%u", c->local_ip, c->local_port);
        if (c->family == AF_INET6 && !c->rem_host[0])
            snprintf(re, sizeof(re), "[%s]:%u", rhost, c->rem_port);
        else
            snprintf(re, sizeof(re), "%s:%u", rhost, c->rem_port);
        rate_str(c->rx_rate, rx, sizeof(rx));
        rate_str(c->tx_rate, tx, sizeof(tx));
        printf("%-4s %-9s %-28.28s %-28.28s %8s %8s %7d %-16.16s %s\n",
               c->proto == PROTO_TCP ? "tcp" : "udp", state_name(c->state),
               le, re, rx, tx, (int)c->pid, c->pname, c->user);
    }
    conn_list_free(&a);
    conn_list_free(&b);
    diag_cleanup();
    return 0;
}

/* One-shot JSON output (array of socket objects, rates from two samples). */
static int dump_json(int dns)
{
    conn_list_t a, b;
    conn_list_init(&a);
    conn_list_init(&b);
    diag_scan(&a, 0);
    struct timespec ts = { .tv_sec = 1, .tv_nsec = 0 };
    nanosleep(&ts, NULL);
    diag_scan(&b, dns);
    compute_rates(&b, &a, 1.0);
    conn_list_sort(&b, SORT_TXRATE, 1);

    printf("[\n");
    for (size_t i = 0; i < b.len; i++) {
        conn_t *c = &b.items[i];
        char pname[128], user[64], host[256];
        json_escape(c->pname, pname, sizeof(pname));
        json_escape(c->user, user, sizeof(user));
        json_escape(c->rem_host, host, sizeof(host));
        printf("  {\"proto\":\"%s\",\"state\":\"%s\","
               "\"local\":\"%s\",\"local_port\":%u,"
               "\"remote\":\"%s\",\"remote_port\":%u,\"remote_host\":\"%s\","
               "\"rx_bytes_per_s\":%.0f,\"tx_bytes_per_s\":%.0f,"
               "\"pid\":%d,\"process\":\"%s\",\"user\":\"%s\","
               "\"rtt_us\":%u,\"retrans\":%u,"
               "\"tx_total\":%llu,\"rx_total\":%llu,\"inode\":%llu}%s\n",
               c->proto == PROTO_TCP ? "tcp" : "udp", state_name(c->state),
               c->local_ip, c->local_port,
               c->rem_ip, c->rem_port, host,
               c->rx_rate, c->tx_rate,
               (int)c->pid, pname, user,
               c->rtt_us, c->retrans,
               (unsigned long long)c->bytes_acked,
               (unsigned long long)c->bytes_received,
               (unsigned long long)c->inode,
               i + 1 < b.len ? "," : "");
    }
    printf("]\n");
    conn_list_free(&a);
    conn_list_free(&b);
    diag_cleanup();
    return 0;
}

int main(int argc, char **argv)
{
    ui_opts_t opts = { .refresh_ms = 1500, .dns = 0, .listen_only = 0 };

    int dump = 0, json = 0;
    static struct option lo[] = {
        { "interval", required_argument, 0, 'i' },
        { "dns",      no_argument,       0, 'd' },
        { "listen",   no_argument,       0, 'l' },
        { "dump",     no_argument,       0,  1  },
        { "json",     no_argument,       0,  2  },
        { "help",     no_argument,       0, 'h' },
        { 0, 0, 0, 0 },
    };
    int c;
    while ((c = getopt_long(argc, argv, "i:dlh", lo, NULL)) != -1) {
        switch (c) {
        case 'i': {
            char *end;
            long v = strtol(optarg, &end, 10);
            if (*optarg == '\0' || *end != '\0' || v < 10 || v > 600000) {
                fprintf(stderr,
                    "portwho: invalid --interval '%s' (10..600000 ms)\n",
                    optarg);
                return 2;
            }
            opts.refresh_ms = (int)v;
            break;
        }
        case 'd': opts.dns = 1; break;
        case 'l': opts.listen_only = 1; break;
        case 1:   dump = 1; break;
        case 2:   json = 1; break;
        case 'h': usage(argv[0]); return 0;
        default:  usage(argv[0]); return 2;
        }
    }
    if (json)
        return dump_json(opts.dns);
    if (dump)
        return dump_once(opts.dns);
    return ui_run(&opts);
}
