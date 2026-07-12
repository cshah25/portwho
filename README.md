# portwho

[![CI](https://github.com/vpintidev/portwho/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/vpintidev/portwho/actions/workflows/ci.yml?query=branch%3Amain)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**Live sockets, connections and per-connection throughput — in one ncurses TUI.**

![portwho in action](docs/demo.gif)

Answering _"who is listening on this port, and who is talking to whom right now?"_
on Linux normally means stitching together `ss`, `lsof`, `nethogs` and
`netstat`. `portwho` unifies them into a single navigable view:

- every **listening socket** and **active connection** (TCP + UDP, IPv4 + IPv6)
- the **process** behind each socket — PID, command, owning user
- **live per-connection throughput** (RX/s and TX/s), like `nethogs` but per
  connection, not just per process
- per-socket detail: RTT, retransmits, total bytes, and a **throughput
  sparkline** (▁▂▃▄▅▆▇█) of the last ~32 samples

…all from a normal user account, with **zero external dependencies** beyond
`ncursesw`.

```
portwho  68 sockets  [netlink]
PROT STATE     LOCAL                    REMOTE                       RX/s     TX/s     PID PROCESS         USER
tcp  ESTAB     127.0.0.1:8080           127.0.0.1:51366                 -   628.6M  272630 nginx           www-data
tcp  ESTAB     10.0.0.12:52778          93.184.216.34:443            2.1K     512B  249610 app-worker      deploy
tcp  LISTEN    127.0.0.1:5432           0.0.0.0:0                       -        -  250316 postgres        postgres
udp  CLOSE     0.0.0.0:41641            0.0.0.0:0                       -        -      -1 -               root
────────────────────────────────────────────────────────────────────────────────────────────────────────────
 TCP  local 10.0.0.12:52778  remote 93.184.216.34:443
```

## Why it exists

There is no small, open-source, dependency-free tool that shows _listening
sockets + active connections + process attribution + live throughput_ together
in a terminal. `ss` has no process throughput, `nethogs` has no socket/state
view, `lsof` has no live rates. `portwho` is the one screen a sysadmin, devops
or pentester actually wants.

## How it works

- **Data source:** a single `NETLINK_SOCK_DIAG` (inet_diag) query — the same
  mechanism `ss` uses — returns inode, uid, state, addresses **and** `tcp_info`
  (byte counters, RTT, retransmits) in one shot. If netlink is unavailable it
  falls back to parsing `/proc/net/{tcp,tcp6,udp,udp6}` (header shows which
  source is active).
- **Throughput:** `tcp_info` exposes cumulative `bytes_acked` / `bytes_received`
  per socket. `portwho` diffs two samples and divides by elapsed time — no
  packet capture, no `CAP_NET_RAW`, no root required.
- **Process attribution:** walks `/proc/<pid>/fd/*`, matching `socket:[inode]`
  links back to sockets.

Running as a normal user you see full detail for your own sockets; run with
`sudo` to attribute and measure sockets owned by other users too.

## Build

Requires a C11 compiler and `libncursesw` (dev headers).

```sh
# Debian/Ubuntu
sudo apt install build-essential libncursesw5-dev pkg-config

make          # builds ./portwho
make test     # runs the unit tests
sudo make install   # installs binary to /usr/local/bin and the man page
```

`make install` also installs the manual page, so `man portwho` works
afterwards. Everything is relocatable via `PREFIX` (e.g. a user-local install
with `make install PREFIX=$HOME/.local`).

## Usage

```sh
portwho                 # interactive TUI, auto-refresh ~1.5s
portwho -l              # start showing LISTEN sockets only
portwho -i 1000         # refresh every 1000 ms
portwho -d              # resolve remote addresses (reverse DNS) at startup
portwho --dump          # one-shot plain-text snapshot (scriptable, no TUI)
portwho --json          # one-shot JSON snapshot (feed into jq / monitoring)
```

The detail panel for the selected socket draws a **throughput sparkline** of
recent samples plus the peak rate. Reverse-DNS results are cached (including
negatives) so toggling `d` never re-hammers the resolver.

```sh
portwho --json | jq '.[] | select(.tx_bytes_per_s > 100000) | {process, remote, tx_bytes_per_s}'
```

### Keys

| Key                              | Action                                                              |
| -------------------------------- | ------------------------------------------------------------------- |
| `↑ ↓` `PgUp` `PgDn` `Home` `End` | navigate                                                            |
| `s`                              | cycle sort column                                                   |
| `S`                              | reverse sort direction                                              |
| `/`                              | text filter (matches address, port, process, user, state)           |
| `l`                              | toggle LISTEN-only                                                  |
| `t`                              | cycle protocol filter (all → tcp → udp)                             |
| `d`                              | toggle reverse-DNS resolution                                       |
| `k`                              | send `SIGTERM` to the selected socket's process (with confirmation) |
| `r`                              | refresh now                                                         |
| `q`                              | quit                                                                |

## Use as a library

The core — socket enumeration, process attribution and throughput deltas —
builds into `libportwho.a` and has **no ncurses dependency**, so you can reuse
it in your own tool. Public headers live under `include/portwho/`.

```c
#include <stdio.h>
#include <portwho/model.h>
#include <portwho/diag.h>

int main(void)
{
    conn_list_t conns;
    conn_list_init(&conns);
    diag_scan(&conns, 0);            /* 0 = skip reverse DNS */
    for (size_t i = 0; i < conns.len; i++) {
        conn_t *c = &conns.items[i];
        printf("%s %s:%u -> %s:%u  pid=%d (%s)\n",
               c->proto == PROTO_TCP ? "tcp" : "udp",
               c->local_ip, c->local_port, c->rem_ip, c->rem_port,
               (int)c->pid, c->pname);
    }
    conn_list_free(&conns);
    return 0;
}
```

Build it against the static library (libc only — no ncurses needed):

```sh
make lib
cc -Iinclude example.c libportwho.a -o example
```

## Notes & limitations

- Reverse DNS (`d` / `-d`) performs **blocking** lookups and is **off by
  default** so the UI never stalls on a slow resolver. Enable it deliberately.
- Per-connection byte rates come from TCP `tcp_info`; UDP sockets have no such
  counters, so their RX/TX show `-`.
- Address decoding assumes a little-endian host (all mainstream Linux
  platforms).

## Layout

The reusable core builds into a static library, `libportwho.a`; the CLI links
against it.

```
include/portwho/       public headers of the core library
  model.h              types, list, address parsing, rate deltas, sort, helpers
  diag.h               socket enumeration API
  hist.h               throughput-history store
src/
  model.c diag.c hist.c   core → libportwho.a
  ui.c main.c             CLI front-end → portwho
  ui.h                    app-internal header
tests/                 unit tests for the core (pure functions + history store)
man/portwho.1          manual page
```

Build only the library with `make lib`; build everything with `make`.

## Security

`portwho` opens no sockets of its own, runs no external commands, and bounds
every parse of kernel/`/proc` data. Builds are hardened (stack canaries,
FORTIFY, full RELRO, PIE, non-exec stack) and verified clean by GCC's static
analyzer. It bundles no third-party code — only the system `ncursesw`. See
[`SECURITY.md`](SECURITY.md) for the full threat model and how to report issues.

## Contributing

Contributions are welcome — see [CONTRIBUTING.md](CONTRIBUTING.md) and the
[code of conduct](CODE_OF_CONDUCT.md). Notable changes are recorded in
[CHANGELOG.md](CHANGELOG.md); CI (build, unit tests, static analysis) runs on
every push and pull request.

Using it day to day? There is an end-user guide in
[`docs/GUIDE.en.md`](docs/GUIDE.en.md).

## License

[MIT](LICENSE) © Vittorio Pinti.
