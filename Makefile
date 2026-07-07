CC      ?= cc
CFLAGS  ?= -O2 -Wall -Wextra -std=c11
# Security hardening (defense in depth):
#   _FORTIFY_SOURCE  compile-time/run-time checks on memcpy/snprintf/... (needs -O)
#   stack-protector  stack canaries against buffer-overflow smashing
#   format-security  reject non-literal format strings at compile time
#   fPIE/PIE + RELRO+BIND_NOW  ASLR-friendly binary, read-only GOT
HARDEN_CFLAGS := -D_FORTIFY_SOURCE=2 -fstack-protector-strong \
                 -Wformat -Wformat-security -Werror=format-security -fPIE
HARDEN_LDFLAGS := -pie -Wl,-z,relro,-z,now

# Public headers live in include/; app-internal headers in src/.
CPPFLAGS += -Iinclude -Isrc
CFLAGS   += $(HARDEN_CFLAGS)
LDFLAGS  += $(HARDEN_LDFLAGS)
CFLAGS   += $(shell pkg-config --cflags ncursesw 2>/dev/null)
LDLIBS   += $(shell pkg-config --libs ncursesw 2>/dev/null || echo -lncursesw)

PREFIX  ?= /usr/local
BINDIR  ?= $(PREFIX)/bin
MANDIR  ?= $(PREFIX)/share/man
MAN1DIR ?= $(MANDIR)/man1

# The reusable core (parsing, attribution, history) is a static library;
# the CLI front-end (ncurses UI + arg parsing) links against it.
LIB       := libportwho.a
LIB_SRC   := src/model.c src/diag.c src/hist.c
LIB_OBJ   := $(LIB_SRC:.c=.o)
APP_SRC   := src/ui.c src/main.c
APP_OBJ   := $(APP_SRC:.c=.o)
BIN       := portwho

TEST_BINS := tests/test_model tests/test_hist

.PHONY: all lib clean install uninstall test

all: $(BIN)

lib: $(LIB)

$(LIB): $(LIB_OBJ)
	$(AR) rcs $@ $(LIB_OBJ)

$(BIN): $(APP_OBJ) $(LIB)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(APP_OBJ) $(LIB) $(LDLIBS)

src/%.o: src/%.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

test: $(TEST_BINS)
	./tests/test_model
	./tests/test_hist

tests/test_model: tests/test_model.c src/model.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^

tests/test_hist: tests/test_hist.c src/hist.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^

clean:
	rm -f $(LIB_OBJ) $(APP_OBJ) $(LIB) $(BIN) $(TEST_BINS)

install: $(BIN)
	install -d $(DESTDIR)$(BINDIR)
	install -m 0755 $(BIN) $(DESTDIR)$(BINDIR)/$(BIN)
	install -d $(DESTDIR)$(MAN1DIR)
	install -m 0644 man/portwho.1 $(DESTDIR)$(MAN1DIR)/portwho.1

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(BIN)
	rm -f $(DESTDIR)$(MAN1DIR)/portwho.1
