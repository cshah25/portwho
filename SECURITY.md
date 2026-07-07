# Security

`portwho` is a small, defensively-written C program. Because it inspects
kernel/`/proc` data and is often run with `sudo`, memory safety is treated as a
first-class concern.

## Threat model

- **Inputs are parsed carefully, not trusted blindly.** The two untrusted-shaped
  input surfaces are the kernel's netlink `sock_diag` responses and the text of
  `/proc/net/*`. Both are produced by the kernel, but the parsers still bound
  every read.
- `portwho` opens **no network sockets of its own**, accepts no remote input,
  runs no shells, and executes no external commands. The only privileged action
  it can take is sending `SIGTERM` to a process **you** select and confirm
  (`k` key).
- Reverse DNS (opt-in) performs outbound resolver queries via `getnameinfo`;
  it is **off by default** precisely so the tool never talks to the network
  unless you ask.

## Memory-safety measures

- All string formatting uses bounded `snprintf` / fixed-width `%.*s`; there are
  no `strcpy`/`strcat`/`sprintf`/`gets` on variable-length data.
- `sscanf` field captures are width-limited (e.g. `%39[0-9A-Fa-f]`, `%8x`).
- Netlink parsing validates message length before dereferencing an
  `inet_diag_msg`, and caps every attribute copy to `sizeof(struct tcp_info)`;
  iteration uses the kernel `NLMSG_OK`/`RTA_OK` bounds macros.
- The dynamic arrays and the history hash table check every allocation and
  degrade gracefully on out-of-memory instead of dereferencing NULL.
- Untrusted display strings (process names from `/proc/<pid>/comm`, reverse-DNS
  host names) are stripped of control bytes at ingestion, so a hostile process
  name or PTR record cannot inject terminal escape sequences into your screen.
- The interactive "kill" action re-validates that the selected socket still
  belongs to the same PID (by inode) against a fresh scan before sending
  `SIGTERM`, closing the PID-reuse race window.
- `--interval` is range-checked (`strtol`, 10–600000 ms) instead of `atoi`, so
  no out-of-range or malformed value is silently accepted.
- Verified clean by GCC's static analyzer (`-fanalyzer`) and built with
  `-Wall -Wextra -Werror=format-security` (zero warnings).

## Build hardening (defense in depth)

The default `make` build enables:

| Protection | Flag | Verified |
|-----------|------|----------|
| Stack canaries | `-fstack-protector-strong` | `__stack_chk_fail` present |
| FORTIFY | `-D_FORTIFY_SOURCE=2` | `*_chk` symbols present |
| Format-string safety | `-Wformat -Wformat-security -Werror=format-security` | build-time |
| Position independence (ASLR) | `-fPIE -pie` | `file` reports PIE |
| Full RELRO | `-Wl,-z,relro,-z,now` | `GNU_RELRO` + `BIND_NOW` |
| Non-executable stack | (default) | `GNU_STACK` without RWE |

## Dependencies / CVE surface

`portwho` bundles **no third-party code**. It links only against the system
`ncursesw` and the C library, which your distribution patches through its normal
security-update channel. There is no vendored dependency for us to ship a CVE
in.

## Reporting a vulnerability

Please report suspected security issues privately to the maintainer rather than
opening a public issue, and allow reasonable time for a fix before disclosure.
