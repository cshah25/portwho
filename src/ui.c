#define _GNU_SOURCE
#include "ui.h"
#include "portwho/model.h"
#include "portwho/diag.h"
#include "portwho/hist.h"

#include <ncurses.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <signal.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>

/* Color pair ids. */
enum { CP_HDR = 1, CP_LISTEN, CP_ESTAB, CP_WAIT, CP_SEL, CP_DIM };

typedef struct {
    conn_list_t cur, prev;
    hist_t      hist;           /* per-inode throughput history */
    double      last_scan;      /* CLOCK_MONOTONIC seconds */

    int   *rows;                /* filtered indices into cur.items */
    size_t rows_len, rows_cap;

    enum sort_key sort_key;
    int  sort_desc;
    int  listen_only;
    int  proto_filter;          /* 0=all, 1=tcp, 2=udp */
    int  dns;
    char filter[64];

    int  sel;                   /* selected row (index into rows) */
    int  top;                   /* first visible row */
    int  fallback;
    char status[128];
} app_t;

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* ---- formatting helpers ---- */

static void fmt_endpoint(const conn_t *c, int remote, char *out, size_t n)
{
    const char *ip = remote ? c->rem_ip : c->local_ip;
    uint16_t port  = remote ? c->rem_port : c->local_port;
    const char *host = (remote && c->rem_host[0]) ? c->rem_host : ip;
    if (c->family == AF_INET6 && !(remote && c->rem_host[0]))
        snprintf(out, n, "[%s]:%u", host, port);
    else
        snprintf(out, n, "%s:%u", host, port);
}

static void fmt_rate(double bps, char *out, size_t n)
{
    if (bps < 1.0)          { snprintf(out, n, "-");            return; }
    if (bps < 1024.0)       { snprintf(out, n, "%.0fB", bps);   return; }
    if (bps < 1024.0*1024)  { snprintf(out, n, "%.1fK", bps/1024.0); return; }
    if (bps < 1024.0*1024*1024)
        { snprintf(out, n, "%.1fM", bps/1024.0/1024.0); return; }
    snprintf(out, n, "%.1fG", bps/1024.0/1024.0/1024.0);
}

/* ---- scanning ---- */

static void rescan(app_t *a)
{
    /* swap cur -> prev, scan fresh into cur */
    conn_list_t tmp = a->prev;
    a->prev = a->cur;
    a->cur = tmp;

    double t = now_sec();
    double dt = a->last_scan > 0 ? t - a->last_scan : 1.0;
    a->last_scan = t;

    diag_scan(&a->cur, a->dns);
    a->fallback = diag_used_fallback();
    compute_rates(&a->cur, &a->prev, dt);

    hist_tick(&a->hist);
    for (size_t i = 0; i < a->cur.len; i++) {
        conn_t *c = &a->cur.items[i];
        hist_add(&a->hist, c->inode, c->tx_rate + c->rx_rate);
    }
    hist_evict(&a->hist, HIST_SAMPLES * 2);

    conn_list_sort(&a->cur, a->sort_key, a->sort_desc);
}

static int match_filter(const app_t *a, const conn_t *c)
{
    if (a->listen_only && c->state != ST_LISTEN)
        return 0;
    if (a->proto_filter == 1 && c->proto != PROTO_TCP) return 0;
    if (a->proto_filter == 2 && c->proto != PROTO_UDP) return 0;
    if (a->filter[0]) {
        char hay[512];
        snprintf(hay, sizeof(hay), "%s %u %s %u %s %s %s %d %s",
                 c->local_ip, c->local_port, c->rem_ip, c->rem_port,
                 c->rem_host, state_name(c->state), c->pname,
                 (int)c->pid, c->user);
        if (!strcasestr(hay, a->filter))
            return 0;
    }
    return 1;
}

static void rebuild_rows(app_t *a)
{
    a->rows_len = 0;
    for (size_t i = 0; i < a->cur.len; i++) {
        if (!match_filter(a, &a->cur.items[i]))
            continue;
        if (a->rows_len == a->rows_cap) {
            size_t ncap = a->rows_cap ? a->rows_cap * 2 : 512;
            int *nr = realloc(a->rows, ncap * sizeof(int));
            if (!nr)
                break;              /* out of memory: keep what we have */
            a->rows = nr;
            a->rows_cap = ncap;
        }
        a->rows[a->rows_len++] = (int)i;
    }
    if (a->sel >= (int)a->rows_len)
        a->sel = (int)a->rows_len - 1;
    if (a->sel < 0)
        a->sel = 0;
}

/* ---- drawing ---- */

static int row_color(const conn_t *c)
{
    switch (c->state) {
    case ST_LISTEN:     return CP_LISTEN;
    case ST_ESTABLISHED:return CP_ESTAB;
    case ST_TIME_WAIT:
    case ST_CLOSE_WAIT:
    case ST_FIN_WAIT1:
    case ST_FIN_WAIT2:
    case ST_CLOSING:
    case ST_CLOSE:      return CP_WAIT;
    default:            return 0;
    }
}

static void draw(app_t *a)
{
    erase();
    int H = LINES, W = COLS;
    int detail_h = 4;
    int table_top = 2;
    int table_bottom = H - 2 - detail_h; /* exclusive */
    int visible = table_bottom - table_top;
    if (visible < 1) visible = 1;

    /* header line */
    attron(COLOR_PAIR(CP_HDR) | A_BOLD);
    char hdr[256];
    snprintf(hdr, sizeof(hdr), " portwho  %zu sockets  %s%s%s ",
             a->rows_len,
             a->proto_filter == 1 ? "TCP " : a->proto_filter == 2 ? "UDP " : "",
             a->listen_only ? "LISTEN-only " : "",
             a->fallback ? "[/proc fallback]" : "[netlink]");
    mvhline(0, 0, ' ', W);
    mvaddnstr(0, 0, hdr, W);
    attroff(COLOR_PAIR(CP_HDR) | A_BOLD);

    /* column header */
    char colh[256];
    snprintf(colh, sizeof(colh),
        "%-4s %-9s %-24s %-24s %8s %8s %7s %-15s %-10s",
        "PROT", "STATE", "LOCAL", "REMOTE", "RX/s", "TX/s",
        "PID", "PROCESS", "USER");
    attron(A_UNDERLINE);
    mvaddnstr(1, 0, colh, W);
    attroff(A_UNDERLINE);

    /* clamp scroll */
    if (a->sel < a->top) a->top = a->sel;
    if (a->sel >= a->top + visible) a->top = a->sel - visible + 1;
    if (a->top < 0) a->top = 0;

    for (int r = 0; r < visible; r++) {
        int ri = a->top + r;
        if (ri >= (int)a->rows_len)
            break;
        const conn_t *c = &a->cur.items[a->rows[ri]];
        char le[160], re[160], rx[12], tx[12], pid[12], line[512];
        fmt_endpoint(c, 0, le, sizeof(le));
        fmt_endpoint(c, 1, re, sizeof(re));
        fmt_rate(c->rx_rate, rx, sizeof(rx));
        fmt_rate(c->tx_rate, tx, sizeof(tx));
        if (c->pid > 0) snprintf(pid, sizeof(pid), "%d", (int)c->pid);
        else            snprintf(pid, sizeof(pid), "-");
        snprintf(line, sizeof(line),
            "%-4s %-9s %-24.24s %-24.24s %8s %8s %7s %-15.15s %-10.10s",
            c->proto == PROTO_TCP ? "tcp" : "udp",
            state_name(c->state), le, re, rx, tx, pid, c->pname, c->user);

        int y = table_top + r;
        int sel = (ri == a->sel);
        int cp = row_color(c);
        if (sel) attron(COLOR_PAIR(CP_SEL) | A_BOLD);
        else if (cp) attron(COLOR_PAIR(cp));
        mvhline(y, 0, ' ', W);
        mvaddnstr(y, 0, line, W);
        if (sel) attroff(COLOR_PAIR(CP_SEL) | A_BOLD);
        else if (cp) attroff(COLOR_PAIR(cp));
    }

    /* detail panel */
    int dy = H - 1 - detail_h;
    mvhline(dy, 0, ACS_HLINE, W);
    if (a->rows_len > 0 && a->sel < (int)a->rows_len) {
        const conn_t *c = &a->cur.items[a->rows[a->sel]];
        char l1[512], l2[512], l3[512];
        snprintf(l1, sizeof(l1),
            " %s  local %s:%u  remote %s:%u",
            c->proto == PROTO_TCP ? "TCP" : "UDP",
            c->local_ip, c->local_port, c->rem_ip, c->rem_port);
        snprintf(l2, sizeof(l2),
            " state %s  pid %d (%s)  user %s  inode %llu%s%s",
            state_name(c->state), (int)c->pid, c->pname, c->user,
            (unsigned long long)c->inode,
            c->rem_host[0] ? "  host " : "", c->rem_host);
        double vals[HIST_SAMPLES];
        char spark[HIST_SAMPLES * 3 + 1];
        int n = hist_get(&a->hist, c->inode, vals);
        if (n > 0)
            spark_render(vals, (size_t)n, spark, sizeof(spark));
        else
            spark[0] = '\0';
        char peak[16];
        double mx = 0;
        for (int k = 0; k < n; k++)
            if (vals[k] > mx) mx = vals[k];
        fmt_rate(mx, peak, sizeof(peak));
        snprintf(l3, sizeof(l3),
            " rtt %.1f ms  retrans %u  tx %llu B  rx %llu B   %s (peak %s/s)",
            c->rtt_us / 1000.0, c->retrans,
            (unsigned long long)c->bytes_acked,
            (unsigned long long)c->bytes_received,
            spark, peak);
        attron(COLOR_PAIR(CP_DIM));
        mvaddnstr(dy + 1, 0, l1, W);
        mvaddnstr(dy + 2, 0, l2, W);
        mvaddnstr(dy + 3, 0, l3, W);
        attroff(COLOR_PAIR(CP_DIM));
    }

    /* footer / status */
    attron(COLOR_PAIR(CP_HDR));
    char foot[256];
    if (a->status[0]) {
        snprintf(foot, sizeof(foot), " %s", a->status);
    } else {
        snprintf(foot, sizeof(foot),
            " q:quit  s:sort(%s%s)  /:filter  l:listen  t:proto  d:dns(%s)  k:kill  r:refresh",
            sort_key_name(a->sort_key), a->sort_desc ? "↓" : "↑",
            a->dns ? "on" : "off");
    }
    mvhline(H - 1, 0, ' ', W);
    mvaddnstr(H - 1, 0, foot, W);
    attroff(COLOR_PAIR(CP_HDR));

    refresh();
}

/* ---- input handlers ---- */

/* Read a short text line from the user at the footer. */
static void prompt_line(const char *label, char *buf, size_t n)
{
    int H = LINES, W = COLS;
    echo();
    curs_set(1);
    nodelay(stdscr, FALSE);
    mvhline(H - 1, 0, ' ', W);
    mvaddstr(H - 1, 0, label);
    move(H - 1, (int)strlen(label));
    getnstr(buf, (int)n - 1);
    noecho();
    curs_set(0);
}

static void do_kill(app_t *a)
{
    if (a->rows_len == 0)
        return;
    const conn_t *c = &a->cur.items[a->rows[a->sel]];
    if (c->pid <= 0) {
        snprintf(a->status, sizeof(a->status),
                 "no pid for this socket (need root?)");
        return;
    }
    char q[128];
    snprintf(q, sizeof(q), " kill %s (pid %d)? [y/N] ", c->pname, (int)c->pid);
    int H = LINES, W = COLS;
    attron(COLOR_PAIR(CP_WAIT) | A_BOLD);
    mvhline(H - 1, 0, ' ', W);
    mvaddnstr(H - 1, 0, q, W);
    attroff(COLOR_PAIR(CP_WAIT) | A_BOLD);
    pid_t target = c->pid;
    uint64_t inode = c->inode;
    nodelay(stdscr, FALSE);
    int ch = getch();
    if (ch == 'y' || ch == 'Y') {
        /* Re-validate against a fresh scan before signalling: the selection
         * was captured before a possibly long confirmation wait, and a PID can
         * be recycled. Only signal if the socket (by inode) still belongs to
         * the same PID. This shrinks the TOCTOU window to a few milliseconds. */
        conn_list_t fresh;
        conn_list_init(&fresh);
        diag_scan(&fresh, 0);
        int still_valid = 0;
        for (size_t i = 0; i < fresh.len; i++)
            if (fresh.items[i].inode == inode && fresh.items[i].pid == target) {
                still_valid = 1;
                break;
            }
        conn_list_free(&fresh);

        if (!still_valid)
            snprintf(a->status, sizeof(a->status),
                     "aborted: socket/pid changed since selection");
        else if (kill(target, SIGTERM) == 0)
            snprintf(a->status, sizeof(a->status),
                     "sent SIGTERM to pid %d", (int)target);
        else
            snprintf(a->status, sizeof(a->status),
                     "kill pid %d failed (permission?)", (int)target);
    } else {
        snprintf(a->status, sizeof(a->status), "kill cancelled");
    }
}

/* ---- main loop ---- */

static void init_colors(void)
{
    if (!has_colors())
        return;
    start_color();
    use_default_colors();
    init_pair(CP_HDR,    COLOR_BLACK,  COLOR_CYAN);
    init_pair(CP_LISTEN, COLOR_GREEN,  -1);
    init_pair(CP_ESTAB,  COLOR_CYAN,   -1);
    init_pair(CP_WAIT,   COLOR_YELLOW, -1);
    init_pair(CP_SEL,    COLOR_BLACK,  COLOR_WHITE);
    init_pair(CP_DIM,    COLOR_WHITE,  -1);
}

int ui_run(const ui_opts_t *opts)
{
    app_t a;
    memset(&a, 0, sizeof(a));
    conn_list_init(&a.cur);
    conn_list_init(&a.prev);
    hist_init(&a.hist);
    a.sort_key = SORT_TXRATE;
    a.sort_desc = 1;
    a.dns = opts->dns;
    a.listen_only = opts->listen_only;

    signal(SIGPIPE, SIG_IGN);
    setlocale(LC_ALL, "");   /* enable UTF-8 glyphs (sparklines) in ncursesw */
    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    curs_set(0);
    init_colors();

    int refresh_ms = opts->refresh_ms > 0 ? opts->refresh_ms : 1500;
    timeout(refresh_ms);

    rescan(&a);
    rebuild_rows(&a);

    int running = 1;
    while (running) {
        draw(&a);
        int ch = getch();
        a.status[0] = '\0';
        switch (ch) {
        case ERR: /* timeout -> auto refresh */
            rescan(&a);
            rebuild_rows(&a);
            break;
        case 'q': case 'Q':
            running = 0;
            break;
        case KEY_UP:   if (a.sel > 0) a.sel--; break;
        case KEY_DOWN: if (a.sel < (int)a.rows_len - 1) a.sel++; break;
        case KEY_PPAGE: a.sel -= 10; if (a.sel < 0) a.sel = 0; break;
        case KEY_NPAGE:
            a.sel += 10;
            if (a.sel > (int)a.rows_len - 1) a.sel = (int)a.rows_len - 1;
            break;
        case KEY_HOME: a.sel = 0; break;
        case KEY_END:  a.sel = (int)a.rows_len - 1; break;
        case 's':
            a.sort_key = (a.sort_key + 1) % SORT_KEY_COUNT;
            conn_list_sort(&a.cur, a.sort_key, a.sort_desc);
            rebuild_rows(&a);
            break;
        case 'S':
            a.sort_desc = !a.sort_desc;
            conn_list_sort(&a.cur, a.sort_key, a.sort_desc);
            rebuild_rows(&a);
            break;
        case 'l': case 'L':
            a.listen_only = !a.listen_only;
            rebuild_rows(&a);
            break;
        case 't': case 'T':
            a.proto_filter = (a.proto_filter + 1) % 3;
            rebuild_rows(&a);
            break;
        case 'd': case 'D':
            a.dns = !a.dns;
            rescan(&a);
            rebuild_rows(&a);
            break;
        case '/': {
            char buf[64] = {0};
            prompt_line(" filter: ", buf, sizeof(buf));
            snprintf(a.filter, sizeof(a.filter), "%s", buf);
            timeout(refresh_ms);
            rebuild_rows(&a);
            break;
        }
        case 'k': case 'K':
            do_kill(&a);
            timeout(refresh_ms);
            break;
        case 'r': case 'R':
            rescan(&a);
            rebuild_rows(&a);
            break;
        default:
            break;
        }
    }

    endwin();
    conn_list_free(&a.cur);
    conn_list_free(&a.prev);
    hist_free(&a.hist);
    free(a.rows);
    diag_cleanup();
    return 0;
}
