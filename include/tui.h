/*
 * tui.h — Terminal User Interface Prototypes
 * ============================================
 * ncurses-based interactive dashboard for browsing and switching
 * installed tool versions.
 */

#ifndef TUI_H
#define TUI_H

#include "vercy.h"

/* ──────────────────── TUI Color Pairs ────────────────────────── */
#define VM_TUI_PAIR_NORMAL   1
#define VM_TUI_PAIR_HEADER   2
#define VM_TUI_PAIR_SELECTED 3
#define VM_TUI_PAIR_ACTIVE   4
#define VM_TUI_PAIR_STATUS   5
#define VM_TUI_PAIR_BORDER   6
#define VM_TUI_PAIR_HELP     7
#define VM_TUI_PAIR_WARN     8

/* ──────────────────── TUI Panel Focus ────────────────────────── */
typedef enum {
    VM_TUI_PANEL_TOOLS    = 0,
    VM_TUI_PANEL_VERSIONS = 1
} vm_tui_panel_t;

/* ──────────────────── TUI State ──────────────────────────────── */
typedef struct {
    /* Tool list panel */
    char    tools[VM_MAX_TOOLS][VM_MAX_TOOL_NAME];
    int     tool_count;
    int     tool_selected;  /* Cursor position in tool list */

    /* Version list panel (for currently selected tool) */
    char    versions[VM_MAX_VERSIONS][VM_MAX_VERSION];
    int     version_count;
    int     version_selected;  /* Cursor position in version list */

    /* Active versions from .tool-versions */
    vm_tool_versions_t active_versions;

    /* UI state */
    vm_tui_panel_t focused_panel;
    bool           use_global_dir;           /* true = global (~/), false = local (cwd) */
    char           status_msg[VM_MAX_LINE];  /* Status bar message */
    int            status_type;              /* 0=info, 1=success, 2=error */

    /* Terminal dimensions */
    int term_rows;
    int term_cols;
} vm_tui_state_t;

/* ──────────────────── Main Entry Point ───────────────────────── */

/*
 * Launch the interactive TUI dashboard.
 * This is the entry point for `vercy tui`.
 * Blocks until the user exits (presses 'q' or Ctrl-C).
 * Returns VM_OK on clean exit.
 */
vm_error_t vm_tui_main(void);

/* ──────────────────── TUI Lifecycle ──────────────────────────── */

/*
 * Initialize ncurses, color pairs, and the TUI state.
 */
vm_error_t vm_tui_init(vm_tui_state_t *state);

/*
 * Clean up ncurses and restore terminal state.
 */
void vm_tui_cleanup(void);

/*
 * Main event loop: render, handle input, repeat.
 */
vm_error_t vm_tui_run(vm_tui_state_t *state);

/* ──────────────────── Rendering ──────────────────────────────── */

/*
 * Render the entire TUI screen.
 */
void vm_tui_render(const vm_tui_state_t *state);

/*
 * Render the header/title bar.
 */
void vm_tui_render_header(const vm_tui_state_t *state);

/*
 * Render the tools panel (left side).
 */
void vm_tui_render_tools(const vm_tui_state_t *state);

/*
 * Render the versions panel (right side).
 */
void vm_tui_render_versions(const vm_tui_state_t *state);

/*
 * Render the help/keybinding bar at the bottom.
 */
void vm_tui_render_help(const vm_tui_state_t *state);

/*
 * Render the status bar.
 */
void vm_tui_render_status(const vm_tui_state_t *state);

/* ──────────────────── Data Loading ───────────────────────────── */

/*
 * Refresh the tool list from ~/.vercy/installs/.
 */
void vm_tui_refresh_tools(vm_tui_state_t *state);

/*
 * Refresh the version list for the currently selected tool.
 */
void vm_tui_refresh_versions(vm_tui_state_t *state);

/*
 * Set a status bar message with a type (info/success/error).
 */
void vm_tui_set_status(vm_tui_state_t *state, int type,
                       const char *fmt, ...) __attribute__((format(printf, 3, 4)));

#endif /* TUI_H */
