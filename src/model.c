#define _GNU_SOURCE
#include "portwho/model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include <sys/socket.h>

void conn_list_init(conn_list_t *l) { l->items = NULL; l->len = 0; l->cap = 0; }

void conn_list_free(conn_list_t *l)
{
    free(l->items);
    l->items = NULL;
    l->len = l->cap = 0;
}

void conn_list_clear(conn_list_t *l) { l->len = 0; }

conn_t *conn_list_push(conn_list_t *l)
{
    if (l->len == l->cap) {
        size_t ncap = l->cap ? l->cap * 2 : 256;
        conn_t *ni = realloc(l->items, ncap * sizeof(*ni));
        if (!ni)
            return NULL;
        l->items = ni;
        l->cap = ncap;
    }
    conn_t *c = &l->items[l->len++];
    memset(c, 0, sizeof(*c));
    return c;
}

const char *state_name(int state)
{
    switch (state) {
    case ST_ESTABLISHED:  return "ESTAB";
    case ST_SYN_SENT:     return "SYN_SENT";
    case ST_SYN_RECV:     return "SYN_RECV";
    case ST_FIN_WAIT1:    return "FIN_WAIT1";
    case ST_FIN_WAIT2:    return "FIN_WAIT2";
    case ST_TIME_WAIT:    return "TIME_WAIT";
    case ST_CLOSE:        return "CLOSE";
    case ST_CLOSE_WAIT:   return "CLOSE_WAIT";
    case ST_LAST_ACK:     return "LAST_ACK";
    case ST_LISTEN:       return "LISTEN";
    case ST_CLOSING:      return "CLOSING";
    case ST_NEW_SYN_RECV: return "SYN_RECV";
    case ST_BOUND_INACTIVE: return "BOUND";
    default:              return "UNKNOWN";
    }
}

/* /proc/net stores addresses as hex in native word order. On little-endian
 * hosts (virtually all Linux machines) the 32-bit word read into s_addr yields
 * the correct network ordering, so inet_ntop renders it directly. */
int parse_hex_addr(const char *hex, int *family, char *out, size_t outlen)
{
    size_t n = strlen(hex);
    if (n <= 8) {
        uint32_t a = (uint32_t)strtoul(hex, NULL, 16);
        struct in_addr in;
        in.s_addr = a;
        *family = AF_INET;
        return inet_ntop(AF_INET, &in, out, outlen) ? 0 : -1;
    } else {
        uint32_t w[4] = {0, 0, 0, 0};
        if (sscanf(hex, "%8x%8x%8x%8x", &w[0], &w[1], &w[2], &w[3]) != 4)
            return -1;
        struct in6_addr in6;
        memcpy(in6.s6_addr, w, sizeof(w));
        *family = AF_INET6;
        return inet_ntop(AF_INET6, &in6, out, outlen) ? 0 : -1;
    }
}

static int cmp_inode(const void *a, const void *b)
{
    const conn_t *x = a, *y = b;
    if (x->inode < y->inode) return -1;
    if (x->inode > y->inode) return 1;
    return 0;
}

void compute_rates(conn_list_t *cur, conn_list_t *prev, double dt)
{
    if (dt <= 0.0)
        dt = 1.0;
    if (prev && prev->len)
        qsort(prev->items, prev->len, sizeof(conn_t), cmp_inode);

    for (size_t i = 0; i < cur->len; i++) {
        conn_t *c = &cur->items[i];
        c->tx_rate = 0.0;
        c->rx_rate = 0.0;
        if (!prev || !prev->len || c->inode == 0)
            continue;
        conn_t key;
        key.inode = c->inode;
        conn_t *p = bsearch(&key, prev->items, prev->len, sizeof(conn_t),
                            cmp_inode);
        if (!p)
            continue;
        if (c->bytes_acked >= p->bytes_acked)
            c->tx_rate = (double)(c->bytes_acked - p->bytes_acked) / dt;
        if (c->bytes_received >= p->bytes_received)
            c->rx_rate = (double)(c->bytes_received - p->bytes_received) / dt;
    }
}

const char *sort_key_name(enum sort_key k)
{
    switch (k) {
    case SORT_PROTO:   return "PROTO";
    case SORT_STATE:   return "STATE";
    case SORT_LOCAL:   return "LOCAL";
    case SORT_REMOTE:  return "REMOTE";
    case SORT_RXRATE:  return "RX/s";
    case SORT_TXRATE:  return "TX/s";
    case SORT_PID:     return "PID";
    case SORT_PROCESS: return "PROCESS";
    default:           return "?";
    }
}

static enum sort_key g_sort_key;
static int g_sort_desc;

static int cmp_generic(const void *a, const void *b)
{
    const conn_t *x = a, *y = b;
    int r = 0;
    switch (g_sort_key) {
    case SORT_PROTO:   r = (int)x->proto - (int)y->proto; break;
    case SORT_STATE:   r = x->state - y->state; break;
    case SORT_LOCAL:   r = (int)x->local_port - (int)y->local_port; break;
    case SORT_REMOTE:  r = strcmp(x->rem_ip, y->rem_ip); break;
    case SORT_RXRATE:  r = (x->rx_rate > y->rx_rate) - (x->rx_rate < y->rx_rate); break;
    case SORT_TXRATE:  r = (x->tx_rate > y->tx_rate) - (x->tx_rate < y->tx_rate); break;
    case SORT_PID:     r = (int)x->pid - (int)y->pid; break;
    case SORT_PROCESS: r = strcmp(x->pname, y->pname); break;
    default: break;
    }
    if (r == 0) /* stable-ish tiebreak by inode */
        r = (x->inode > y->inode) - (x->inode < y->inode);
    return g_sort_desc ? -r : r;
}

void conn_list_sort(conn_list_t *l, enum sort_key key, int descending)
{
    g_sort_key = key;
    g_sort_desc = descending;
    if (l->len)
        qsort(l->items, l->len, sizeof(conn_t), cmp_generic);
}

size_t spark_render(const double *vals, size_t n, char *out, size_t outlen)
{
    static const char *blocks[8] = {
        "\xe2\x96\x81", "\xe2\x96\x82", "\xe2\x96\x83", "\xe2\x96\x84",
        "\xe2\x96\x85", "\xe2\x96\x86", "\xe2\x96\x87", "\xe2\x96\x88",
    };
    double mx = 0.0;
    for (size_t i = 0; i < n; i++)
        if (vals[i] > mx)
            mx = vals[i];

    size_t written = 0;
    size_t pos = 0;
    for (size_t i = 0; i < n; i++) {
        int lvl = 0;
        if (mx > 0.0) {
            lvl = (int)(vals[i] / mx * 7.0 + 0.5);
            if (lvl < 0) lvl = 0;
            if (lvl > 7) lvl = 7;
        }
        if (pos + 4 > outlen) /* 3 bytes + NUL */
            break;
        memcpy(out + pos, blocks[lvl], 3);
        pos += 3;
        written++;
    }
    if (outlen)
        out[pos < outlen ? pos : outlen - 1] = '\0';
    return written;
}

void json_escape(const char *in, char *out, size_t outlen)
{
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        char tmp[8];
        const char *rep;
        size_t rl;
        switch (*p) {
        case '"':  rep = "\\\""; rl = 2; break;
        case '\\': rep = "\\\\"; rl = 2; break;
        case '\n': rep = "\\n";  rl = 2; break;
        case '\r': rep = "\\r";  rl = 2; break;
        case '\t': rep = "\\t";  rl = 2; break;
        default:
            if (*p < 0x20) {
                snprintf(tmp, sizeof(tmp), "\\u%04x", *p);
                rep = tmp; rl = 6;
            } else {
                tmp[0] = (char)*p; tmp[1] = '\0';
                rep = tmp; rl = 1;
            }
        }
        if (o + rl + 1 > outlen)
            break;
        memcpy(out + o, rep, rl);
        o += rl;
    }
    if (outlen)
        out[o < outlen ? o : outlen - 1] = '\0';
}
