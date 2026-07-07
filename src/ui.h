#ifndef PORTWHO_UI_H
#define PORTWHO_UI_H

typedef struct {
    int    refresh_ms;   /* auto-refresh interval */
    int    dns;          /* start with reverse DNS on */
    int    listen_only;  /* start filtered to LISTEN */
} ui_opts_t;

/* Run the interactive TUI until the user quits. Returns process exit code. */
int ui_run(const ui_opts_t *opts);

#endif /* PORTWHO_UI_H */
