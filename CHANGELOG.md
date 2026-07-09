# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Changed
- Reorganized the repository into a C library skeleton: the reusable core
  (`model`, `diag`, `hist`) now builds into `libportwho.a` with public headers
  under `include/portwho/`, and the CLI links against it.

### Added
- GitHub Actions CI (build, unit tests, `gcc -fanalyzer`, artifact-tracking check).
- `.clang-format`, `.editorconfig`, `CONTRIBUTING.md`, `CODE_OF_CONDUCT.md`.
- `diag_cleanup()` to release the reverse-DNS cache.

### Fixed
- Recognize the `TCP_BOUND_INACTIVE` sock_diag pseudo-state (kernel >= 6.11):
  state 13 now displays as `BOUND` instead of `UNKNOWN`.
- Adversarial code review (5 confirmed issues):
  - **Terminal escape-sequence injection**: control bytes in process names and
    reverse-DNS host names are now stripped at ingestion.
  - **Unchecked `realloc`** of the UI row index (`rebuild_rows`): now uses a
    temporary and fails safe on OOM instead of leaking and dereferencing NULL.
  - **PID-reuse race** in the kill action: the target PID is re-validated by
    socket inode against a fresh scan before `SIGTERM`.
  - **Reverse-DNS cache leak**: freed via `diag_cleanup()` on exit.
  - **`--interval` overflow**: parsed with a range-checked `strtol`.

## [1.0.0] - 2026-07-08

### Added
- Live TUI (ncurses) unifying listening sockets and active connections
  (TCP/UDP, IPv4/IPv6) with per-process attribution and owning user.
- Per-connection live throughput (RX/s, TX/s) from `tcp_info` byte-counter
  deltas via `NETLINK_SOCK_DIAG`, with a `/proc/net` fallback.
- Detail panel with RTT, retransmits, byte totals and a throughput sparkline.
- Interactive sort, text filter, listen-only and protocol filters, and
  confirmed process kill (`SIGTERM`).
- Reverse-DNS resolution (opt-in) with an in-process cache.
- Non-interactive `--dump` (plain text) and `--json` output modes.
- Manual page `portwho(1)`.
- Build hardening: stack protector, `_FORTIFY_SOURCE=2`, full RELRO, PIE,
  non-executable stack.

[Unreleased]: https://github.com/vpintidev/portwho/compare/v1.0.0...HEAD
[1.0.0]: https://github.com/vpintidev/portwho/releases/tag/v1.0.0
