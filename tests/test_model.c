/* Unit tests for the pure functions in model.c. No ncurses / no /proc. */
#define _GNU_SOURCE
#include "portwho/model.h"

#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

static int failures;
#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s\n", msg); failures++; } \
    else         { printf("ok:   %s\n", msg); } \
} while (0)

static void test_parse_ipv4(void)
{
    int fam;
    char out[46];
    /* "0100007F" is 127.0.0.1 as stored little-endian in /proc/net/tcp. */
    CHECK(parse_hex_addr("0100007F", &fam, out, sizeof(out)) == 0, "v4 parse ok");
    CHECK(fam == AF_INET, "v4 family");
    CHECK(strcmp(out, "127.0.0.1") == 0, "v4 == 127.0.0.1");

    /* 0.0.0.0 (wildcard listener) */
    CHECK(parse_hex_addr("00000000", &fam, out, sizeof(out)) == 0, "v4 any ok");
    CHECK(strcmp(out, "0.0.0.0") == 0, "v4 == 0.0.0.0");
}

static void test_parse_ipv6(void)
{
    int fam;
    char out[46];
    /* IPv6 loopback ::1 -> last word 0x01000000 in native order. */
    CHECK(parse_hex_addr("00000000000000000000000001000000",
                         &fam, out, sizeof(out)) == 0, "v6 parse ok");
    CHECK(fam == AF_INET6, "v6 family");
    CHECK(strcmp(out, "::1") == 0, "v6 == ::1");
}

static void test_rates(void)
{
    conn_list_t cur, prev;
    conn_list_init(&cur);
    conn_list_init(&prev);

    conn_t *p = conn_list_push(&prev);
    p->inode = 42;
    p->bytes_acked = 1000;
    p->bytes_received = 500;

    conn_t *c = conn_list_push(&cur);
    c->inode = 42;
    c->bytes_acked = 3000;      /* +2000 over 2s -> 1000 B/s */
    c->bytes_received = 1500;   /* +1000 over 2s ->  500 B/s */

    /* an inode with no history -> zero rates, no crash */
    conn_t *c2 = conn_list_push(&cur);
    c2->inode = 99;
    c2->bytes_acked = 12345;

    compute_rates(&cur, &prev, 2.0);
    CHECK(cur.items[0].tx_rate == 1000.0, "tx rate = 1000 B/s");
    CHECK(cur.items[0].rx_rate == 500.0,  "rx rate = 500 B/s");
    CHECK(cur.items[1].tx_rate == 0.0,    "unmatched inode -> 0 tx");

    conn_list_free(&cur);
    conn_list_free(&prev);
}

static void test_sort(void)
{
    conn_list_t l;
    conn_list_init(&l);
    conn_t *a = conn_list_push(&l); a->inode = 1; a->tx_rate = 10;
    conn_t *b = conn_list_push(&l); b->inode = 2; b->tx_rate = 99;
    conn_t *c = conn_list_push(&l); c->inode = 3; c->tx_rate = 50;

    conn_list_sort(&l, SORT_TXRATE, 1); /* descending */
    CHECK(l.items[0].tx_rate == 99, "sort desc: top is 99");
    CHECK(l.items[2].tx_rate == 10, "sort desc: bottom is 10");

    conn_list_sort(&l, SORT_TXRATE, 0); /* ascending */
    CHECK(l.items[0].tx_rate == 10, "sort asc: top is 10");
    conn_list_free(&l);
}

static void test_spark(void)
{
    char out[128];
    double v[5] = { 0, 1, 2, 3, 4 };
    size_t glyphs = spark_render(v, 5, out, sizeof(out));
    CHECK(glyphs == 5, "spark: 5 glyphs");
    /* lowest value -> ▁ (0xE2 0x96 0x81), highest -> █ (0xE2 0x96 0x88) */
    CHECK((unsigned char)out[0] == 0xe2 && (unsigned char)out[2] == 0x81,
          "spark: first glyph is lowest block");
    CHECK((unsigned char)out[12] == 0xe2 && (unsigned char)out[14] == 0x88,
          "spark: last glyph is full block");

    /* all zeros -> all lowest, no divide-by-zero */
    double z[3] = { 0, 0, 0 };
    CHECK(spark_render(z, 3, out, sizeof(out)) == 3, "spark: zeros ok");

    /* tiny buffer must not overflow */
    CHECK(spark_render(v, 5, out, 4) == 1, "spark: respects outlen");
}

static void test_json_escape(void)
{
    char out[128];
    json_escape("a\"b\\c\nd", out, sizeof(out));
    CHECK(strcmp(out, "a\\\"b\\\\c\\nd") == 0, "json: escapes quote/backslash/nl");
    json_escape("plain", out, sizeof(out));
    CHECK(strcmp(out, "plain") == 0, "json: plain passthrough");
}

static void test_state_name(void)
{
    CHECK(strcmp(state_name(ST_LISTEN), "LISTEN") == 0, "state: LISTEN");
    CHECK(strcmp(state_name(ST_NEW_SYN_RECV), "SYN_RECV") == 0, "state: 12=SYN_RECV");
    /* kernel >= 6.11 sock_diag pseudo-state; must not read as UNKNOWN */
    CHECK(strcmp(state_name(ST_BOUND_INACTIVE), "BOUND") == 0, "state: 13=BOUND");
    CHECK(strcmp(state_name(999), "UNKNOWN") == 0, "state: out-of-range=UNKNOWN");
}

int main(void)
{
    test_parse_ipv4();
    test_parse_ipv6();
    test_rates();
    test_sort();
    test_spark();
    test_json_escape();
    test_state_name();
    printf("\n%s (%d failure%s)\n",
           failures ? "TESTS FAILED" : "ALL TESTS PASSED",
           failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
