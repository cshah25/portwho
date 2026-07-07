# portwho — Usage Guide

> **Live sockets, connections and per-connection throughput — in one ncurses TUI.**

## What is portwho / when to reach for it

`portwho` answers a single question fast: *"who is listening on this port, and who is talking to whom right now?"* It puts every listening socket and active connection (TCP + UDP, IPv4 + IPv6) on one screen, attributes each to its **process, PID and user**, and shows **live per-connection throughput** (RX/s, TX/s) — think `ss` + `lsof` + `nethogs` collapsed into a single navigable view. Reach for it when a machine feels "busy" and you want to know *which connection and which process* is responsible, when you need to see what's exposed to the network, or when hunting a suspicious outbound connection.

---

## Install & run

```sh
make            # builds ./portwho
./portwho       # launch the interactive TUI (auto-refresh ~1.5s)
```

Flags:

| Flag | Long form | What it does |
|------|-----------|--------------|
| `-i MS` | `--interval MS` | Auto-refresh interval in milliseconds (default `1500`) |
| `-d` | `--dns` | Resolve remote addresses (reverse DNS) at startup |
| `-l` | `--listen` | Start filtered to LISTEN sockets only |
| `--dump` | | Print one plain-text snapshot to stdout and exit (no TUI) |
| `--json` | | Print one JSON snapshot and exit (no TUI) |
| `-h` | `--help` | Show help and exit |

**Tip — run as root for full visibility.** As a normal user you see full detail (PID, process, throughput) only for **your own** sockets; other users' sockets appear with `PID -1`. Run with `sudo ./portwho` to attribute and measure everyone's sockets.

`--dump` and `--json` take two samples ~1 second apart to compute rates, then print once — ideal for scripts and monitoring.

---

## The screen at a glance

```
 portwho  71 sockets  [netlink]                                            ← HEADER: name, visible count, active filters, data source
PROT STATE     LOCAL                    REMOTE                   RX/s     TX/s     PID PROCESS         USER   ← COLUMN HEADER
tcp  ESTAB     127.0.0.1:39999          127.0.0.1:51366             -   628.6M  272630 nc              vittorio
tcp  ESTAB     192.168.1.129:52778      160.79.104.10:443        2.1K     512B  249610 chrome          vittorio   ← TABLE rows (selected row highlighted)
tcp  LISTEN    127.0.0.1:5912           0.0.0.0:0                   -        -  250316 code            vittorio
udp  CLOSE     0.0.0.0:41641            0.0.0.0:0                   -        -      -1 -               root
────────────────────────────────────────────────────────────────────────────────────────────────────────
 TCP  local 192.168.1.129:52778  remote 160.79.104.10:443                  ← DETAIL PANEL (the selected socket)
 state ESTAB  pid 249610 (chrome)  user vittorio  inode 1892344
 rtt 18.4 ms  retrans 0  tx 91020 B  rx 1348771 B   ▁▂▃▄▅▆▇█ (peak 2.1M/s)
 q:quit  s:sort(TX/s↓)  /:filter  l:listen  t:proto  d:dns(off)  k:kill  r:refresh   ← FOOTER (or a status message)
```

- **Header** — tool name, number of sockets currently visible, any active filters (`TCP`/`UDP`, `LISTEN-only`), and the data source: `[netlink]` (fast path) or `[/proc fallback]`.
- **Table** — one row per socket. The current row is highlighted; rows are color-coded by state.
- **Detail panel** — three dense lines about the selected socket, including a live throughput **sparkline**.
- **Footer** — the key hints (with current sort column/direction and DNS state), or a transient status message after an action (e.g. "sent SIGTERM to pid 249610").

---

## Understanding the columns

| Column | Meaning / how to read it |
|--------|--------------------------|
| **PROT** | Protocol: `tcp` or `udp`. |
| **STATE** | Socket state. For TCP, the connection lifecycle (see below). Listeners show `LISTEN`; most UDP rows show `CLOSE` (UDP is stateless — treat it as "just a socket"). |
| **LOCAL** | Your side: `ip:port`. `0.0.0.0` (or `[::]`) means "all interfaces"; `127.0.0.1` means loopback-only. IPv6 is shown as `[addr]:port`. |
| **REMOTE** | The other end: `ip:port`. For listeners this is `0.0.0.0:0` (no peer yet). With DNS on, the resolved hostname replaces the IP. |
| **RX/s** | Receive rate (bytes/second, human-readable: `B`/`K`/`M`/`G`). `-` means idle or not measurable. |
| **TX/s** | Transmit rate (bytes/second). Same formatting as RX/s. |
| **PID** | Owning process id. `-` (internally `-1`) means the socket is owned by another user and you lack permission to see it — try `sudo`. |
| **PROCESS** | Command name of the owning process (e.g. `nginx`, `chrome`, `sshd`). |
| **USER** | The user that owns the process/socket. |

### TCP STATE values, plainly

| State | What it typically means |
|-------|-------------------------|
| `LISTEN` | A server socket waiting for incoming connections. This is an *exposed service*. |
| `ESTAB` | An established, live connection — data can flow. |
| `SYN_SENT` | You initiated a connection; waiting for the peer to answer. Stuck here = peer unreachable/filtered. |
| `SYN_RECV` | A half-open incoming connection (handshake in progress). A flood of these can indicate a SYN scan/flood. |
| `FIN_WAIT1` / `FIN_WAIT2` | Your side started closing; waiting for the peer to finish the shutdown. |
| `CLOSE_WAIT` | The *peer* closed, but **your app hasn't closed its end**. Piling up = a socket/file-descriptor leak in the local app. |
| `TIME_WAIT` | Connection fully closed, kernel is briefly holding the tuple to catch stray packets. Many of these = lots of short-lived connections (normal for busy web/DB clients). |
| `CLOSING` / `LAST_ACK` | Rare, transient shutdown corner cases. |
| `CLOSE` | Closed / no connection. Most UDP sockets report this. |

### RX/s & TX/s — where the numbers come from

Rates are computed from TCP `tcp_info` cumulative byte counters (`bytes_received` / `bytes_acked`): `portwho` diffs two samples and divides by elapsed time. No packet capture, no root, no `CAP_NET_RAW`. Consequences:

- **UDP has no such counters**, so UDP rows always show `-` for RX/s and TX/s.
- A brand-new connection shows `-` until a second sample exists.

### Color coding (by state)

| Color | States |
|-------|--------|
| **Green** | `LISTEN` — services accepting connections |
| **Cyan** | `ESTAB` — live connections |
| **Yellow** | Any wait/closing state (`TIME_WAIT`, `CLOSE_WAIT`, `FIN_WAIT1/2`, `CLOSING`, `CLOSE`) |
| Default | Everything else |

The **selected** row is shown reversed (black on white), overriding its state color.

---

## The detail panel

Selecting a row (arrow keys) fills the three-line panel at the bottom:

- **rtt** — smoothed round-trip time to the peer, in milliseconds. Low (single-digit ms) = nearby/fast; high (100s of ms) = distant or congested. `0` for sockets with no RTT (e.g. listeners, UDP).
- **retrans** — total TCP retransmissions on this socket. `0` is healthy; a climbing number signals packet loss or a flaky link.
- **tx / rx** — *total* bytes sent/received over the socket's lifetime (cumulative, not a rate). Good for spotting "this connection has already moved 4 GB".
- **Sparkline** `▁▂▃▄▅▆▇█` — the combined throughput (RX+TX) over roughly the last ~32 refresh samples, drawn as a mini bar chart. Rising bars = ramping up; a flat floor = idle. The trailing **(peak …/s)** is the highest rate seen in that window, so you can gauge burst behavior at a glance.

---

## Keys / interactions

| Key | Action |
|-----|--------|
| `↑` / `↓` | Move selection up / down one row |
| `PgUp` / `PgDn` | Jump 10 rows up / down |
| `Home` / `End` | Jump to first / last row |
| `s` | Cycle the **sort column** (PROTO → STATE → LOCAL → REMOTE → RX/s → TX/s → PID → PROCESS → back) |
| `S` | Reverse the **sort direction** (ascending ⇄ descending) |
| `/` | Text **filter** prompt — matches address, port, process, user, or state (case-insensitive) |
| `l` | Toggle **LISTEN-only** view |
| `t` | Cycle **protocol filter**: all → tcp → udp |
| `d` | Toggle **reverse-DNS** resolution on/off |
| `k` | **Kill** the selected socket's process — sends `SIGTERM` after a `[y/N]` confirmation |
| `r` | **Refresh** now (don't wait for the next auto-tick) |
| `q` | Quit |

---

## Common use cases

### 1. What is listening on my machine?
Press **`l`** to show only `LISTEN` sockets. Scan the green rows: each is an exposed or local service. Watch the **LOCAL** column — `127.0.0.1` is local-only (safe), while `0.0.0.0`/`[::]` is reachable from the network. Add **`/`** and type a port or process to narrow (e.g. `/8080`).

### 2. Which process is hammering the network right now?
`portwho` starts sorted by **TX/s descending**, so the top row is usually your loudest sender. Press **`s`** to switch the sort column to **RX/s** to find the biggest *downloader* instead, and **`S`** to flip direction. Read the **PROCESS**/**PID**/**USER** columns on the top row — that's your culprit. Open the detail panel to see the sparkline confirm a sustained vs. bursty pattern.

### 3. Who is this remote IP?
Select the connection, press **`d`** to enable reverse DNS. The **REMOTE** column swaps the IP for a hostname (results are cached, including failures, so toggling `d` won't re-hammer the resolver). Press `d` again to go back to raw IPs. *(DNS is blocking — see Gotchas.)*

### 4. Find and kill a rogue connection's process
Sort/filter down to the offending row, select it, then press **`k`**. Confirm the `kill <proc> (pid N)? [y/N]` prompt with **`y`**. `portwho` sends `SIGTERM`; the footer reports success or "permission?" (you may need `sudo`). A `PID -1` row can't be killed — you don't own it.

### 5. Suspicious outbound connection hunt (blue-team / pentest)
Press **`t`** to limit to `tcp`. Sort by **REMOTE** (`s`) to group connections by peer, or scan `ESTAB` (cyan) rows for connections to unexpected external IPs. Press **`d`** to resolve names — a beacon to a random cloud host or a raw IP with steady low-rate TX/s (check the sparkline) is worth investigating. Note the **PROCESS**/**USER**: an established outbound connection owned by an unexpected process is a red flag. Use **`/`** to filter to a suspect port (e.g. `/4444`).

### 6. Scripting / monitoring with `--json` + `jq`
Pipe a one-shot JSON snapshot into `jq`:

```sh
# Top talkers: connections sending more than 100 KB/s
portwho --json | jq '.[] | select(.tx_bytes_per_s > 100000) | {process, remote, tx_bytes_per_s}'

# Everything currently LISTENing, as process → local port
portwho --json | jq -r '.[] | select(.state=="LISTEN") | "\(.process)\t:\(.local_port)"'

# Established connections grouped/counted by process
portwho --json | jq -r '.[] | select(.state=="ESTAB") | .process' | sort | uniq -c | sort -rn
```

Each JSON object includes: `proto`, `state`, `local`, `local_port`, `remote`, `remote_port`, `remote_host`, `rx_bytes_per_s`, `tx_bytes_per_s`, `pid`, `process`, `user`, `rtt_us`, `retrans`, `tx_total`, `rx_total`, `inode`.

---

## Reading it like a pro: quick heuristics

- **Lots of `TIME_WAIT`** → many short-lived connections (a busy HTTP/DB client). Usually normal; only worry if you exhaust local ports.
- **`CLOSE_WAIT` piling up** → the local app accepted a close from the peer but never closed its own socket = a file-descriptor/socket leak. Look at the **PROCESS** and fix/restart it.
- **Unexpected `LISTEN` on `0.0.0.0`/`[::]`** → a service exposed to the whole network. If it should be local-only, it should be bound to `127.0.0.1`.
- **`PID -1` / `PROCESS -`** → the socket belongs to another user; you lack visibility. Re-run with **`sudo`**.
- **Rising `retrans` or high `rtt`** in the detail panel → packet loss or a slow/distant path.
- **Steady low TX/s to an odd remote** → possible beacon/exfil; resolve it with `d` and check the owning process.
- **A single `ESTAB` row dominating TX/s** with a tall sparkline → your bandwidth hog; that's the one to throttle or kill.

---

## Gotchas & limitations

- **Reverse DNS is blocking and off by default.** Enabling `d`/`-d` does synchronous lookups; a slow resolver can briefly stall the UI. Results (including negatives) are cached, so repeated toggles are cheap. Enable it deliberately.
- **UDP has no byte rates.** UDP sockets expose no `tcp_info` counters, so their RX/s and TX/s always show `-`.
- **Little-endian assumption.** Address decoding assumes a little-endian host — true for all mainstream Linux platforms (x86-64, most ARM).
- **Normal-user vs. root visibility.** Without `sudo` you get full detail only for your own sockets; other users' rows show `PID -1`, no process name, and no throughput. Root sees and can attribute/kill everything.
- **`--dump`/`--json` take ~1 second** (two samples) before printing, by design, so rates are meaningful.

---

## YouTube demo script (60–90 seconds)

A run-of-show the creator can follow on camera. Beats + exact keypresses.

| Time | Beat | On camera |
|------|------|-----------|
| 0:00–0:08 | **Hook** | "One screen for who's listening and who's talking — no more juggling ss, lsof and nethogs." Launch: `sudo ./portwho` |
| 0:08–0:20 | **The layout** | Point to header (socket count + `[netlink]`), the color-coded table (green = LISTEN, cyan = ESTAB, yellow = closing), and the detail panel. |
| 0:20–0:32 | **Top talker** | It's already sorted by TX/s. Highlight the top row's **PROCESS**. Press **`↓`** onto it — the **sparkline** in the detail panel spikes. "That's the connection eating your uplink." |
| 0:32–0:44 | **Flip the sort** | Press **`s`** to move to RX/s (biggest downloader), then **`S`** to reverse. "Same tool, any angle." |
| 0:44–0:56 | **What's exposed?** | Press **`l`** — LISTEN-only. Scan the green rows. "Anything on 0.0.0.0 is reachable from the network." Press **`l`** again to go back. |
| 0:56–1:08 | **Who is that?** | Select an ESTAB row to a remote IP, press **`d`**. The IP becomes a hostname. "Reverse DNS, on demand." |
| 1:08–1:22 | **Kill it** | Select a rogue connection, press **`k`**, confirm with **`y`**. Footer: "sent SIGTERM to pid …". "Found it, killed it — without leaving the tool." |
| 1:22–1:30 | **Outro** | Press **`q`**. "Zero dependencies beyond ncurses, runs without root. Link below." |

*Optional cutaway:* drop to a shell and run `portwho --json | jq '.[] | select(.tx_bytes_per_s > 100000)'` to show it scripts, too.
