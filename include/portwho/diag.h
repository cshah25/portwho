#ifndef PORTWHO_DIAG_H
#define PORTWHO_DIAG_H

#include "portwho/model.h"

/* Fill `out` with the current set of TCP+UDP sockets (v4+v6), attributing
 * pid/comm/user. Uses netlink sock_diag, falling back to /proc/net on failure.
 * If `resolve_dns` is nonzero, remote addresses get a reverse-DNS lookup.
 * Returns 0 on success (even if partial), -1 on total failure. */
int diag_scan(conn_list_t *out, int resolve_dns);

/* True if the last diag_scan used the /proc fallback rather than netlink. */
int diag_used_fallback(void);

/* Release resources held across scans (the reverse-DNS cache). Call once when
 * done using the API. Safe to call even if diag_scan was never invoked. */
void diag_cleanup(void);

#endif /* PORTWHO_DIAG_H */
