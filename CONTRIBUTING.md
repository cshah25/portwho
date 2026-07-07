# Contributing to portwho

Thanks for your interest in improving `portwho`! This document explains how the
project is laid out and what we expect from a contribution.

## Project layout

```
portwho/
├── include/portwho/   # public headers of the core library
│   ├── model.h         diag.h   hist.h
├── src/               # implementation
│   ├── model.c diag.c hist.c    # → libportwho.a (reusable core)
│   ├── ui.c main.c              # → portwho (CLI front-end)
│   └── ui.h                     # app-internal header
├── tests/             # unit tests for the pure/core functions
├── man/               # manual page (portwho.1)
├── docs/              # user guide, design notes
└── Makefile
```

The core (`model`, `diag`, `hist`) builds into a static library
`libportwho.a`; the CLI links against it. Keep the core free of ncurses and of
process-global UI state so it stays reusable and testable.

## Building and testing

```sh
make          # builds libportwho.a and the portwho binary
make test     # builds and runs the unit tests — must print ALL TESTS PASSED
make lib      # builds only the static library
```

Every change must build cleanly with the default flags (`-Wall -Wextra
-Werror=format-security`, no warnings) and keep the tests green. New behaviour
in the core should come with a test in `tests/`.

## Coding style

- C11, 4-space indentation, 80-column soft limit. A `.clang-format` and an
  `.editorconfig` are provided — run `clang-format -i` on files you touch.
- Bound every buffer operation (`snprintf`, width-limited `sscanf`, no
  `strcpy`/`sprintf` on variable-length data).
- Check every allocation; fail gracefully rather than dereferencing NULL.
- Prefer small, single-purpose functions; match the surrounding style.

## Do not commit build artifacts

`portwho`, `libportwho.a`, `*.o` and the test binaries are produced by `make`
and are git-ignored. Never add them to a commit.

## Submitting changes

1. **Fork** the repository and clone your fork (external contributors do not
   need write access to this repo).
2. Create a topic branch off `main`.
3. Keep commits focused; write clear messages.
4. Ensure `make && make test` pass locally (CI runs the same on every PR).
5. Push to your fork and open a pull request describing the problem and the
   change. If it fixes a bug, describe how to reproduce it.

`main` is protected: every change lands through a pull request, and the CI
check must be green before a PR can be merged.

## Security issues

Please report suspected vulnerabilities privately rather than in a public
issue. See [SECURITY.md](SECURITY.md).

## License

By contributing you agree that your contributions are licensed under the
project's [MIT License](LICENSE).
