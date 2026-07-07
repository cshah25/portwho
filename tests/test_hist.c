/* Unit tests for the per-inode history store. */
#define _GNU_SOURCE
#include "portwho/hist.h"

#include <stdio.h>

static int failures;
#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s\n", msg); failures++; } \
    else         { printf("ok:   %s\n", msg); } \
} while (0)

static void test_ring_order(void)
{
    hist_t h;
    hist_init(&h);
    hist_tick(&h);
    for (int i = 1; i <= 5; i++)
        hist_add(&h, 7, (double)i * 10);
    double out[HIST_SAMPLES];
    int n = hist_get(&h, 7, out);
    CHECK(n == 5, "hist: 5 samples stored");
    CHECK(out[0] == 10 && out[4] == 50, "hist: chronological order");
    CHECK(hist_get(&h, 999, out) == 0, "hist: unknown inode -> 0");
    hist_free(&h);
}

static void test_ring_wrap(void)
{
    hist_t h;
    hist_init(&h);
    hist_tick(&h);
    for (int i = 0; i < HIST_SAMPLES + 5; i++)
        hist_add(&h, 3, (double)i);
    double out[HIST_SAMPLES];
    int n = hist_get(&h, 3, out);
    CHECK(n == HIST_SAMPLES, "hist: caps at HIST_SAMPLES");
    /* oldest retained value is (total-1) - (HIST_SAMPLES-1) */
    int last = HIST_SAMPLES + 5 - 1;
    CHECK(out[HIST_SAMPLES - 1] == (double)last, "hist: newest is last");
    CHECK(out[0] == (double)(last - (HIST_SAMPLES - 1)), "hist: oldest is correct");
    hist_free(&h);
}

static void test_evict(void)
{
    hist_t h;
    hist_init(&h);
    hist_tick(&h);
    hist_add(&h, 1, 5);   /* touched at tick 1 */
    for (int t = 0; t < 10; t++)
        hist_tick(&h);
    hist_add(&h, 2, 9);   /* touched at tick 11 */
    hist_evict(&h, 3);    /* drop entries older than 3 ticks */
    double out[HIST_SAMPLES];
    CHECK(hist_get(&h, 1, out) == 0, "evict: stale inode removed");
    CHECK(hist_get(&h, 2, out) == 1, "evict: fresh inode kept");
    hist_free(&h);
}

static void test_many(void)
{
    hist_t h;
    hist_init(&h);
    hist_tick(&h);
    for (uint64_t i = 1; i <= 2000; i++)   /* forces growth */
        hist_add(&h, i, (double)i);
    double out[HIST_SAMPLES];
    CHECK(hist_get(&h, 1, out) == 1 && out[0] == 1.0, "grow: first survives");
    CHECK(hist_get(&h, 2000, out) == 1 && out[0] == 2000.0, "grow: last survives");
    hist_free(&h);
}

int main(void)
{
    test_ring_order();
    test_ring_wrap();
    test_evict();
    test_many();
    printf("\n%s (%d failure%s)\n",
           failures ? "TESTS FAILED" : "ALL TESTS PASSED",
           failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
