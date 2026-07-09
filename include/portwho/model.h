#ifndef PORTWHO_MODEL_H
#define PORTWHO_MODEL_H

#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>

/* TCP connection states, matching the kernel's include/net/tcp_states.h values
 * (idiag_state from sock_diag uses this numbering). Prefixed ST_ instead of
 * TCP_ to avoid clashing with the TCP_* enum in <netinet/tcp.h>. */
enum tcp_state {
    ST_ESTABLISHED = 1,
    ST_SYN_SENT,
    ST_SYN_RECV,
    ST_FIN_WAIT1,
    ST_FIN_WAIT2,
    ST_TIME_WAIT,
    ST_CLOSE,
    ST_CLOSE_WAIT,
    ST_LAST_ACK,
    ST_LISTEN,
    ST_CLOSING,
    ST_NEW_SYN_RECV,
    ST_BOUND_INACTIVE,   /* pseudo-state for inet_diag, kernel >= 6.11 */
    ST_MAX
};

enum proto { PROTO_TCP, PROTO_UDP };

/* A single socket / connection endpoint plus resolved metadata and rates. */
typedef struct {
    enum proto proto;
    int        family;        /* AF_INET or AF_INET6 */
    char       local_ip[46];  /* presentation form */
    char       rem_ip[46];
    uint16_t   local_port;
    uint16_t   rem_port;
    int        state;         /* enum tcp_state */
    uint64_t   inode;
    uid_t      uid;

    /* Cumulative byte counters (from tcp_info); 0 if unavailable. */
    uint64_t   bytes_acked;   /* bytes we sent and got ACKed (tx) */
    uint64_t   bytes_received;/* bytes received (rx) */
    uint32_t   rtt_us;        /* smoothed RTT in microseconds */
    uint32_t   retrans;       /* total retransmits */

    /* Derived per refresh. */
    double     tx_rate;       /* bytes/s */
    double     rx_rate;       /* bytes/s */

    /* Resolved by attribution pass. */
    pid_t pid;                /* -1 if unknown */
    char  pname[64];          /* process comm, "-" if unknown */
    char  user[33];           /* username, or numeric uid */
    char  rem_host[128];      /* reverse-DNS name, empty until resolved */
} conn_t;

typedef struct {
    conn_t *items;
    size_t  len;
    size_t  cap;
} conn_list_t;

void conn_list_init(conn_list_t *l);
void conn_list_free(conn_list_t *l);
void conn_list_clear(conn_list_t *l);
conn_t *conn_list_push(conn_list_t *l);

const char *state_name(int state);

/* Parse a /proc/net-style hex address ("0100007F" or 32 hex chars for v6)
 * into a presentation string; sets *family. Returns 0 on success. */
int parse_hex_addr(const char *hex, int *family, char *out, size_t outlen);

/* Compute tx_rate/rx_rate for every conn in `cur` by matching inodes against
 * `prev` (which will be sorted in place by inode) over dt seconds. */
void compute_rates(conn_list_t *cur, conn_list_t *prev, double dt);

/* Sort keys for the UI. */
enum sort_key {
    SORT_PROTO, SORT_STATE, SORT_LOCAL, SORT_REMOTE,
    SORT_RXRATE, SORT_TXRATE, SORT_PID, SORT_PROCESS,
    SORT_KEY_COUNT
};
const char *sort_key_name(enum sort_key k);
void conn_list_sort(conn_list_t *l, enum sort_key key, int descending);

/* Render `n` values as a Unicode block sparkline (▁▂▃▄▅▆▇█) into `out`.
 * Scales to the largest value in the window. Each glyph is 3 UTF-8 bytes, so
 * outlen must be >= n*3 + 1. Returns the number of glyphs written. */
size_t spark_render(const double *vals, size_t n, char *out, size_t outlen);

/* Copy `in` into `out` with JSON string escaping (no surrounding quotes). */
void json_escape(const char *in, char *out, size_t outlen);

#endif /* PORTWHO_MODEL_H */
