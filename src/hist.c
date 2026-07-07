#define _GNU_SOURCE
#include "portwho/hist.h"

#include <stdlib.h>
#include <string.h>

/* Open-addressing hash table keyed by inode. */

void hist_init(hist_t *h)
{
    h->slots = calloc(256, sizeof(hist_entry_t));
    h->cap = h->slots ? 256 : 0;   /* cap 0 disables the store on OOM */
    h->tick = 0;
}

void hist_free(hist_t *h)
{
    free(h->slots);
    h->slots = NULL;
    h->cap = 0;
}

void hist_tick(hist_t *h)
{
    h->tick++;
}

static size_t slot_index(size_t cap, uint64_t inode)
{
    /* Fibonacci-ish mix, then mask into the (power-of-two) table. */
    uint64_t x = inode * 1099511628211ull;
    return (size_t)(x ^ (x >> 29)) & (cap - 1);
}

static hist_entry_t *find_or_add(hist_t *h, uint64_t inode);

static void hist_grow(hist_t *h)
{
    size_t oldcap = h->cap;
    hist_entry_t *old = h->slots;
    hist_entry_t *ns = calloc(oldcap * 2, sizeof(hist_entry_t));
    if (!ns)
        return;                 /* out of memory: keep the smaller table */
    h->cap = oldcap * 2;
    h->slots = ns;
    for (size_t i = 0; i < oldcap; i++) {
        if (!old[i].used)
            continue;
        hist_entry_t *e = find_or_add(h, old[i].inode);
        if (e)                  /* always true right after growth, but be safe */
            *e = old[i];
    }
    free(old);
}

static hist_entry_t *find_or_add(hist_t *h, uint64_t inode)
{
    size_t i = slot_index(h->cap, inode);
    size_t probes = 0;
    while (h->slots[i].used) {
        if (h->slots[i].inode == inode)
            return &h->slots[i];
        i = (i + 1) & (h->cap - 1);
        if (++probes >= h->cap)
            return NULL;
    }
    h->slots[i].used = 1;
    h->slots[i].inode = inode;
    h->slots[i].count = 0;
    h->slots[i].head = 0;
    return &h->slots[i];
}

void hist_add(hist_t *h, uint64_t inode, double value)
{
    if (inode == 0 || h->cap == 0 || !h->slots)
        return;
    /* Keep load factor under ~0.7. */
    hist_entry_t *e = find_or_add(h, inode);
    if (!e) {
        hist_grow(h);
        e = find_or_add(h, inode);
        if (!e)
            return;
    }
    e->samples[e->head] = value;
    e->head = (e->head + 1) % HIST_SAMPLES;
    if (e->count < HIST_SAMPLES)
        e->count++;
    e->last_tick = h->tick;

    /* opportunistic grow check */
    if (e->count == 1) {
        size_t used = 0;
        for (size_t i = 0; i < h->cap; i++)
            if (h->slots[i].used)
                used++;
        if (used * 10 >= h->cap * 7)
            hist_grow(h);
    }
}

int hist_get(const hist_t *h, uint64_t inode, double *out)
{
    if (h->cap == 0 || !h->slots)
        return 0;
    size_t i = slot_index(h->cap, inode);
    size_t probes = 0;
    while (h->slots[i].used) {
        if (h->slots[i].inode == inode) {
            const hist_entry_t *e = &h->slots[i];
            int start = (e->head - e->count + HIST_SAMPLES) % HIST_SAMPLES;
            for (int k = 0; k < e->count; k++)
                out[k] = e->samples[(start + k) % HIST_SAMPLES];
            return e->count;
        }
        i = (i + 1) & (h->cap - 1);
        if (++probes >= h->cap)
            break;
    }
    return 0;
}

void hist_evict(hist_t *h, uint32_t max_age)
{
    /* Rebuild the table with survivors only. Marking slots unused in place
     * would break linear-probe chains (the tombstone problem), so we rehash. */
    size_t cap = h->cap;
    hist_entry_t *old = h->slots;
    hist_entry_t *ns = calloc(cap, sizeof(hist_entry_t));
    if (!ns)
        return;                 /* OOM: keep current table, skip eviction */
    h->slots = ns;

    for (size_t i = 0; i < cap; i++) {
        if (!old[i].used)
            continue;
        if (h->tick - old[i].last_tick > max_age)
            continue;
        hist_entry_t *e = find_or_add(h, old[i].inode);
        if (e)
            *e = old[i];
    }
    free(old);
}
