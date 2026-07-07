#ifndef PORTWHO_HIST_H
#define PORTWHO_HIST_H

#include <stdint.h>
#include <stddef.h>

/* Per-inode throughput history: a ring buffer of recent total (tx+rx) rates,
 * used to draw a sparkline. Entries not touched for a while are evicted. */

#define HIST_SAMPLES 32

typedef struct {
    uint64_t inode;
    double   samples[HIST_SAMPLES];
    int      count;      /* how many valid samples (<= HIST_SAMPLES) */
    int      head;       /* next write position */
    uint32_t last_tick;  /* generation of the last update */
    int      used;
} hist_entry_t;

typedef struct {
    hist_entry_t *slots;
    size_t        cap;
    uint32_t      tick;
} hist_t;

void   hist_init(hist_t *h);
void   hist_free(hist_t *h);

/* Advance the generation counter (call once per refresh, before updates). */
void   hist_tick(hist_t *h);

/* Record a sample for `inode`. */
void   hist_add(hist_t *h, uint64_t inode, double value);

/* Copy the chronological samples for `inode` into `out` (size HIST_SAMPLES).
 * Returns the number of samples, 0 if the inode is unknown. */
int    hist_get(const hist_t *h, uint64_t inode, double *out);

/* Drop entries not updated within the last `max_age` ticks. */
void   hist_evict(hist_t *h, uint32_t max_age);

#endif /* PORTWHO_HIST_H */
