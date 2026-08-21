/*
 * tui.c — Interactive Terminal User Interface
 * =============================================
 * ncurses-based dashboard for browsing and switching installed
 * tool versions interactively.
 *
 * Layout:
 * ┌──────────────────────────────────────────────────────┐
 * │  ╔════════════════════════════════════════════════╗   │
 * │  ║      VERCY — Toolchain Dashboard           ║   │
 * │  ╚════════════════════════════════════════════════╝   │
 * │                                                      │
 * │  ┌── Installed Tools ──┐  ┌── Versions ──────────┐  │
 * │  │ ▸ node              │  │   18.19.0             │  │
 * │  │   python3           │  │ ★ 20.11.0  [active]  │  │
 * │  │   go                │  │   21.6.1              │  │
 * │  │   gcc               │  │   22.0.0              │  │
 * │  │   rust              │  │                       │  │
 * │  └─────────────────────┘  └───────────────────────┘  │
 * │                                                      │
 * │  [↑/↓] Navigate  [Enter] Set Active  [q] Quit       │
 * │  [i] Install New  [d] Delete Version  [Tab] Switch   │
 * │  Status: node 20.11.0 active in ./project            │
 * └──────────────────────────────────────────────────────┘
 *
 * Copyright (c) 2026 vercy contributors
 * SPDX-License-Identifier: MIT
 */

#define _POSIX_C_SOURCE 200809L

#include "vercy.h"
#include "tui.h"
#include "utils.h"

#include <ncurses.h>
#include <stdarg.h>
#include <locale.h>


/* ══════════════════════════════════════════════════════════════════
 *  CONSTANTS
 * ══════════════════════════════════════════════════════════════════ */

/* Minimum terminal size required */
#define MIN_ROWS 20
#define MIN_COLS 60

/* Panel geometry ratios */
#define HEADER_HEIGHT    4
#define FOOTER_HEIGHT    4
#define PANEL_GAP        2
#define TOOL_PANEL_RATIO 0.35  /* 35% of width for tools panel */

/* Box-drawing characters (Unicode) */
#define BOX_H  "─"
#define BOX_V  "│"
#define BOX_TL "╭"
#define BOX_TR "╮"
#define BOX_BL "╰"
#define BOX_BR "╯"
#define BOX_LT "├"
#define BOX_RT "┤"

/* Custom color indices for init_color() if terminal supports it */
#define CUSTOM_BG       16
#define CUSTOM_CYAN     17
#define CUSTOM_GREEN    18
#define CUSTOM_YELLOW   19
#define CUSTOM_MAGENTA  20


/* ══════════════════════════════════════════════════════════════════
 *  TUI INITIALIZATION
 * ══════════════════════════════════════════════════════════════════ */

vm_error_t vm_tui_init(vm_tui_state_t *state)
{
    memset(state, 0, sizeof(*state));

    /* Set locale for Unicode support (box-drawing chars, etc.) */
    setlocale(LC_ALL, "");

    /* Initialize ncurses */
    initscr();            /* Start ncurses mode                        */
    cbreak();             /* Disable line buffering (char-at-a-time)   */
    noecho();             /* Don't echo keypresses to screen           */
    keypad(stdscr, TRUE); /* Enable arrow keys, F-keys, etc.           */
    curs_set(0);          /* Hide the cursor                           */
    timeout(100);         /* Non-blocking getch() with 100ms timeout   */
    start_color();        /* Enable color support                      */
    use_default_colors(); /* Allow transparent/default terminal colors */

    /* ── Define Color Pairs ───────────────────────────────────────
     * Color pairs map a foreground + background combination to an ID.
     * We use the terminal's default background (-1) for transparency.
     */
    init_pair(VM_TUI_PAIR_NORMAL,   COLOR_WHITE,   -1);
    init_pair(VM_TUI_PAIR_HEADER,   COLOR_CYAN,    -1);
    init_pair(VM_TUI_PAIR_SELECTED, COLOR_BLACK,   COLOR_CYAN);
    init_pair(VM_TUI_PAIR_ACTIVE,   COLOR_GREEN,   -1);
    init_pair(VM_TUI_PAIR_STATUS,   COLOR_YELLOW,  -1);
    init_pair(VM_TUI_PAIR_BORDER,   COLOR_CYAN,    -1);
    init_pair(VM_TUI_PAIR_HELP,     COLOR_WHITE,   -1);
    init_pair(VM_TUI_PAIR_WARN,     COLOR_RED,     -1);

    /* Get terminal dimensions */
    getmaxyx(stdscr, state->term_rows, state->term_cols);

    /* Check minimum size */
    if (state->term_rows < MIN_ROWS || state->term_cols < MIN_COLS) {
        endwin();
        fprintf(stderr,
            VM_COLOR_RED "Error" VM_COLOR_RESET
            ": terminal too small (%dx%d). Minimum: %dx%d\n",
            state->term_cols, state->term_rows, MIN_COLS, MIN_ROWS);
        return VM_ERR_IO;
    }

    /* Initialize state */
    state->focused_panel = VM_TUI_PANEL_TOOLS;
    state->tool_selected = 0;
    state->version_selected = 0;
    state->use_global_dir = false;
    snprintf(state->status_msg, sizeof(state->status_msg),
             "Welcome to vercy TUI. Press 'q' to quit.");
    state->status_type = 0;

    /* Load data */
    vm_tui_refresh_tools(state);

    /* Load active versions from .tool-versions */
    char tv_path[VM_MAX_PATH];
    if (vm_find_tool_versions(NULL, tv_path, sizeof(tv_path)) == VM_OK) {
        vm_read_tool_versions(tv_path, &state->active_versions);
    }

    return VM_OK;
}


void vm_tui_cleanup(void)
{
    /* Restore terminal to normal state */
    curs_set(1);  /* Show cursor again  */
    echo();       /* Re-enable echo     */
    nocbreak();   /* Re-enable line buf */
    endwin();     /* End ncurses mode   */
}


/* ══════════════════════════════════════════════════════════════════
 *  DATA LOADING
 * ══════════════════════════════════════════════════════════════════ */

void vm_tui_refresh_tools(vm_tui_state_t *state)
{
    state->tool_count = vm_list_installed_tools(
        state->tools, VM_MAX_TOOLS);

    if (state->tool_count < 0) state->tool_count = 0;

    /* Also add known tools that aren't installed (greyed out) */
    for (int i = 0; i < VM_TOOL_COUNT; i++) {
        bool found = false;
        for (int j = 0; j < state->tool_count; j++) {
            if (strcmp(state->tools[j], VM_TOOLS[i].name) == 0) {
                found = true;
                break;
            }
        }
        if (!found && state->tool_count < VM_MAX_TOOLS) {
            snprintf(state->tools[state->tool_count],
                     VM_MAX_TOOL_NAME, "%s", VM_TOOLS[i].name);
            state->tool_count++;
        }
    }

    /* Clamp selection */
    if (state->tool_selected >= state->tool_count) {
        state->tool_selected = state->tool_count > 0
            ? state->tool_count - 1 : 0;
    }

    /* Refresh versions for the selected tool */
    vm_tui_refresh_versions(state);
}


void vm_tui_refresh_versions(vm_tui_state_t *state)
{
    if (state->tool_count == 0) {
        state->version_count = 0;
        return;
    }

    const char *tool = state->tools[state->tool_selected];
    state->version_count = vm_list_installed_versions(
        tool, state->versions, VM_MAX_VERSIONS);

    if (state->version_count < 0) state->version_count = 0;

    /* Clamp selection */
    if (state->version_selected >= state->version_count) {
        state->version_selected = state->version_count > 0
            ? state->version_count - 1 : 0;
    }
}


void vm_tui_set_status(vm_tui_state_t *state, int type,
                       const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(state->status_msg, sizeof(state->status_msg), fmt, ap);
    va_end(ap);
    state->status_type = type;
}


/* ══════════════════════════════════════════════════════════════════
 *  RENDERING HELPERS
 * ══════════════════════════════════════════════════════════════════ */

/*
 * Draw a box with a title using Unicode box-drawing characters.
 */
static void draw_box(int y, int x, int h, int w,
                     const char *title, int color_pair, bool focused)
{
    int border_pair = focused ? VM_TUI_PAIR_SELECTED : color_pair;

    attron(COLOR_PAIR(border_pair));

    /* Top border */
    mvprintw(y, x, "%s", BOX_TL);
    for (int i = 1; i < w - 1; i++) {
        mvprintw(y, x + i, "%s", BOX_H);
    }
    mvprintw(y, x + w - 1, "%s", BOX_TR);

    /* Side borders */
    for (int i = 1; i < h - 1; i++) {
        mvprintw(y + i, x, "%s", BOX_V);
        mvprintw(y + i, x + w - 1, "%s", BOX_V);
    }

    /* Bottom border */
    mvprintw(y + h - 1, x, "%s", BOX_BL);
    for (int i = 1; i < w - 1; i++) {
        mvprintw(y + h - 1, x + i, "%s", BOX_H);
    }
    mvprintw(y + h - 1, x + w - 1, "%s", BOX_BR);

    attroff(COLOR_PAIR(border_pair));

    /* Title */
    if (title) {
        int title_len = (int)strlen(title);
        int title_x = x + (w - title_len - 4) / 2;
        if (title_x < x + 2) title_x = x + 2;

        mvprintw(y, title_x, " ");
        attron(COLOR_PAIR(VM_TUI_PAIR_HEADER) | A_BOLD);
        printw("%s", title);
        attroff(COLOR_PAIR(VM_TUI_PAIR_HEADER) | A_BOLD);
        printw(" ");
    }
}


/* ══════════════════════════════════════════════════════════════════
 *  RENDERING
 * ══════════════════════════════════════════════════════════════════ */

void vm_tui_render_header(const vm_tui_state_t *state)
{
    int cols = state->term_cols;

    /* Title bar background */
    attron(COLOR_PAIR(VM_TUI_PAIR_HEADER) | A_BOLD);

    /* Center the title */
    const char *title = "VERCY  —  Toolchain Dashboard";
    char full_title[128];
    snprintf(full_title, sizeof(full_title), "%s  %s", title, state->use_global_dir ? "[GLOBAL ~/.tool-versions]" : "[LOCAL ./.tool-versions]");
    int title_len = (int)strlen(full_title);
    int pad = (cols - title_len) / 2;

    mvhline(1, 0, ' ', cols);
    mvprintw(1, pad, "%s", full_title);

    attroff(COLOR_PAIR(VM_TUI_PAIR_HEADER) | A_BOLD);

    /* Version info on the right */
    attron(COLOR_PAIR(VM_TUI_PAIR_NORMAL) | A_DIM);
    mvprintw(1, cols - 10, "v%s", VM_VERSION_STRING);
    attroff(COLOR_PAIR(VM_TUI_PAIR_NORMAL) | A_DIM);

    /* Separator line */
    attron(COLOR_PAIR(VM_TUI_PAIR_BORDER));
    mvhline(2, 1, ACS_HLINE, cols - 2);
    attroff(COLOR_PAIR(VM_TUI_PAIR_BORDER));
}


void vm_tui_render_tools(const vm_tui_state_t *state)
{
    int panel_x = 1;
    int panel_y = HEADER_HEIGHT;
    int panel_w = (int)(state->term_cols * TOOL_PANEL_RATIO);
    int panel_h = state->term_rows - HEADER_HEIGHT - FOOTER_HEIGHT;
    bool focused = (state->focused_panel == VM_TUI_PANEL_TOOLS);

    draw_box(panel_y, panel_x, panel_h, panel_w,
             "Installed Tools", VM_TUI_PAIR_BORDER, focused);

    /* Render tool list */
    int content_y = panel_y + 1;
    int content_x = panel_x + 2;
    int max_visible = panel_h - 2;

    /* Scroll offset calculation */
    int scroll_offset = 0;
    if (state->tool_selected >= max_visible) {
        scroll_offset = state->tool_selected - max_visible + 1;
    }

    for (int i = 0; i < max_visible && (i + scroll_offset) < state->tool_count; i++) {
        int idx = i + scroll_offset;
        bool is_selected = (idx == state->tool_selected);
        bool has_versions = false;

        /* Check if this tool has any installed versions */
        char versions[1][VM_MAX_VERSION];
        int ver_count = vm_list_installed_versions(
            state->tools[idx], versions, 1);
        has_versions = (ver_count > 0);

        /* Highlight the selected item */
        if (is_selected && focused) {
            attron(COLOR_PAIR(VM_TUI_PAIR_SELECTED) | A_BOLD);
            mvhline(content_y + i, panel_x + 1, ' ', panel_w - 2);
        } else if (is_selected) {
            attron(A_BOLD);
        }

        /* Tool icon/indicator */
        if (is_selected) {
            mvprintw(content_y + i, content_x, "%s ", VM_SYM_BULLET);
        } else {
            mvprintw(content_y + i, content_x, "  ");
        }

        /* Tool name */
        if (has_versions) {
            if (!(is_selected && focused)) {
                attron(COLOR_PAIR(VM_TUI_PAIR_NORMAL));
            }
            printw("%-*s", panel_w - 6,  state->tools[idx]);
        } else {
            if (!(is_selected && focused)) {
                attron(A_DIM);
            }
            printw("%-*s", panel_w - 6, state->tools[idx]);
            if (!(is_selected && focused)) {
                attroff(A_DIM);
            }
        }

        /* Get the display name */
        const vm_tool_meta_t *meta = vm_get_tool_meta(state->tools[idx]);
        if (meta && !is_selected) {
            attron(A_DIM);
            /* Display name is shown if there's room */
            attroff(A_DIM);
        }

        if (is_selected && focused) {
            attroff(COLOR_PAIR(VM_TUI_PAIR_SELECTED) | A_BOLD);
        } else if (is_selected) {
            attroff(A_BOLD);
        } else {
            attroff(COLOR_PAIR(VM_TUI_PAIR_NORMAL));
        }
    }

    /* Show "no tools" message if empty */
    if (state->tool_count == 0) {
        attron(A_DIM);
        mvprintw(content_y + 1, content_x, "No tools installed.");
        mvprintw(content_y + 2, content_x, "Run: vercy install <tool> <ver>");
        attroff(A_DIM);
    }
}


void vm_tui_render_versions(const vm_tui_state_t *state)
{
    int tool_panel_w = (int)(state->term_cols * TOOL_PANEL_RATIO);
    int panel_x = tool_panel_w + PANEL_GAP;
    int panel_y = HEADER_HEIGHT;
    int panel_w = state->term_cols - panel_x - 1;
    int panel_h = state->term_rows - HEADER_HEIGHT - FOOTER_HEIGHT;
    bool focused = (state->focused_panel == VM_TUI_PANEL_VERSIONS);

    /* Panel title includes the selected tool name */
    char title[128];
    if (state->tool_count > 0) {
        const vm_tool_meta_t *meta = vm_get_tool_meta(
            state->tools[state->tool_selected]);
        const char *display = meta ? meta->display
                                   : state->tools[state->tool_selected];
        snprintf(title, sizeof(title), "%s Versions", display);
    } else {
        snprintf(title, sizeof(title), "Versions");
    }

    draw_box(panel_y, panel_x, panel_h, panel_w,
             title, VM_TUI_PAIR_BORDER, focused);

    int content_y = panel_y + 1;
    int content_x = panel_x + 2;
    int max_visible = panel_h - 2;

    /* Get active version for this tool */
    const char *active_ver = NULL;
    if (state->tool_count > 0) {
        active_ver = vm_lookup_version(
            &state->active_versions,
            state->tools[state->tool_selected]);
    }

    /* Scroll offset */
    int scroll_offset = 0;
    if (state->version_selected >= max_visible) {
        scroll_offset = state->version_selected - max_visible + 1;
    }

    for (int i = 0; i < max_visible &&
         (i + scroll_offset) < state->version_count; i++) {
        int idx = i + scroll_offset;
        bool is_selected = (idx == state->version_selected);
        bool is_active = (active_ver &&
            strcmp(state->versions[idx], active_ver) == 0);

        /* Highlight selected item */
        if (is_selected && focused) {
            attron(COLOR_PAIR(VM_TUI_PAIR_SELECTED) | A_BOLD);
            mvhline(content_y + i, panel_x + 1, ' ', panel_w - 2);
        }

        /* Active version marker */
        if (is_active) {
            if (!(is_selected && focused)) {
                attron(COLOR_PAIR(VM_TUI_PAIR_ACTIVE) | A_BOLD);
            }
            mvprintw(content_y + i, content_x, "%s ", VM_SYM_STAR);
        } else {
            mvprintw(content_y + i, content_x, "  ");
        }

        /* Version number */
        printw("%-*s", panel_w - 18, state->versions[idx]);

        /* Active badge */
        if (is_active) {
            printw("[active]");
            if (!(is_selected && focused)) {
                attroff(COLOR_PAIR(VM_TUI_PAIR_ACTIVE) | A_BOLD);
            }
        }

        if (is_selected && focused) {
            attroff(COLOR_PAIR(VM_TUI_PAIR_SELECTED) | A_BOLD);
        }
    }

    /* Show "no versions" message if empty */
    if (state->version_count == 0 && state->tool_count > 0) {
        attron(A_DIM);
        mvprintw(content_y + 1, content_x, "No versions installed.");
        mvprintw(content_y + 2, content_x, "Press [i] to install.");
        attroff(A_DIM);
    }
}


void vm_tui_render_help(const vm_tui_state_t *state)
{
    int y = state->term_rows - FOOTER_HEIGHT + 1;

    /* Separator */
    attron(COLOR_PAIR(VM_TUI_PAIR_BORDER));
    mvhline(y - 1, 1, ACS_HLINE, state->term_cols - 2);
    attroff(COLOR_PAIR(VM_TUI_PAIR_BORDER));

    /* Keybinding help */
    attron(COLOR_PAIR(VM_TUI_PAIR_HELP));

    mvprintw(y, 2, " ");
    attron(A_BOLD); printw("[↑/↓]"); attroff(A_BOLD); printw(" Nav  ");
    attron(A_BOLD); printw("[Enter]"); attroff(A_BOLD); printw(" Set Active  ");
    attron(A_BOLD); printw("[Tab]"); attroff(A_BOLD); printw(" Switch Panel  ");
    attron(A_BOLD); printw("[q]"); attroff(A_BOLD); printw(" Quit");

    mvprintw(y + 1, 2, " ");
    attron(A_BOLD); printw("[i]"); attroff(A_BOLD); printw(" Install  ");
    attron(A_BOLD); printw("[d]"); attroff(A_BOLD); printw(" Delete  ");
    attron(A_BOLD); printw("[r]"); attroff(A_BOLD); printw(" Refresh  ");
    attron(A_BOLD); printw("[g]"); attroff(A_BOLD); printw(" Toggle Global/Local");

    attroff(COLOR_PAIR(VM_TUI_PAIR_HELP));
}


void vm_tui_render_status(const vm_tui_state_t *state)
{
    int y = state->term_rows - 1;

    /* Status bar with appropriate color */
    int color_pair;
    switch (state->status_type) {
        case 1:  color_pair = VM_TUI_PAIR_ACTIVE; break;  /* Success */
        case 2:  color_pair = VM_TUI_PAIR_WARN;   break;  /* Error   */
        default: color_pair = VM_TUI_PAIR_STATUS;  break;  /* Info    */
    }

    attron(COLOR_PAIR(color_pair));
    mvhline(y, 0, ' ', state->term_cols);
    mvprintw(y, 2, " %s", state->status_msg);
    attroff(COLOR_PAIR(color_pair));
}


void vm_tui_render(const vm_tui_state_t *state)
{
    erase();  /* Clear the screen buffer (doesn't flicker like clear()) */

    vm_tui_render_header(state);
    vm_tui_render_tools(state);
    vm_tui_render_versions(state);
    vm_tui_render_help(state);
    vm_tui_render_status(state);

    refresh(); /* Push the buffer to the terminal */
}


/* ══════════════════════════════════════════════════════════════════
 *  INPUT HANDLING & EVENT LOOP
 * ══════════════════════════════════════════════════════════════════ */

/*
 * Handle the Enter key: set the selected version as active.
 */
static void handle_set_active(vm_tui_state_t *state)
{
    if (state->tool_count == 0 || state->version_count == 0) {
        vm_tui_set_status(state, 2, "No version to activate.");
        return;
    }

    const char *tool = state->tools[state->tool_selected];
    const char *version = state->versions[state->version_selected];

    /* Write to .tool-versions */
    char tv_path[VM_MAX_PATH];
    char target_dir[VM_MAX_PATH];
    
    if (state->use_global_dir) {
        const char *home = getenv("HOME");
        if (!home) home = getenv("USERPROFILE");
        if (!home) {
            vm_tui_set_status(state, 2, "Cannot determine HOME directory.");
            return;
        }
        snprintf(target_dir, sizeof(target_dir), "%s", home);
    } else {
        if (getcwd(target_dir, sizeof(target_dir)) == NULL) {
            vm_tui_set_status(state, 2, "Cannot determine current directory.");
            return;
        }
    }

    int n = snprintf(tv_path, sizeof(tv_path), "%s/%s", target_dir, VM_TOOL_VERSIONS);
    if (n < 0 || (size_t)n >= sizeof(tv_path)) {
        /* Truncated */
        return;
    }

    vm_error_t err = vm_write_tool_versions(tv_path, tool, version);
    if (err == VM_OK) {
        vm_tui_set_status(state, 1,
            "%s Set %s %s as active in %s",
            VM_SYM_CHECK, tool, version, target_dir);
        /* Refresh active versions */
        vm_read_tool_versions(tv_path, &state->active_versions);
    } else {
        vm_tui_set_status(state, 2,
            "%s Failed to write .tool-versions", VM_SYM_CROSS);
    }
}


/*
 * Handle the 'i' key: prompt for a version to install.
 * Uses a mini input dialog within ncurses.
 */
static void handle_install_prompt(vm_tui_state_t *state)
{
    if (state->tool_count == 0) {
        vm_tui_set_status(state, 2, "No tool selected.");
        return;
    }

    const char *tool = state->tools[state->tool_selected];

    /* Draw input prompt */
    int prompt_y = state->term_rows / 2;
    int prompt_x = state->term_cols / 4;
    int prompt_w = state->term_cols / 2;

    attron(COLOR_PAIR(VM_TUI_PAIR_HEADER) | A_BOLD);
    mvhline(prompt_y - 1, prompt_x, ' ', prompt_w);
    mvhline(prompt_y,     prompt_x, ' ', prompt_w);
    mvhline(prompt_y + 1, prompt_x, ' ', prompt_w);

    mvprintw(prompt_y - 1, prompt_x + 2, "Install %s version:", tool);
    mvprintw(prompt_y + 1, prompt_x + 2,
             "[Enter] confirm  [Esc] cancel");
    attroff(COLOR_PAIR(VM_TUI_PAIR_HEADER) | A_BOLD);

    /* Enable cursor and echo for input */
    curs_set(1);
    echo();

    /* Read version string */
    char version_input[VM_MAX_VERSION];
    mvgetnstr(prompt_y, prompt_x + 2, version_input, VM_MAX_VERSION - 1);

    /* Restore cursor state */
    curs_set(0);
    noecho();

    vm_trim(version_input);

    if (strlen(version_input) == 0) {
        vm_tui_set_status(state, 0, "Install cancelled.");
        return;
    }

    vm_tui_set_status(state, 0,
        "Installing %s %s... (this may take a while)",
        tool, version_input);
    vm_tui_render(state);

    /* Perform the install (download + extract) */
    char url[VM_MAX_URL];
    vm_error_t err = vm_get_download_url(tool, version_input,
                                         url, sizeof(url));
    if (err != VM_OK) {
        vm_tui_set_status(state, 2,
            "%s No download URL for %s %s",
            VM_SYM_CROSS, tool, version_input);
        return;
    }

    /* Create install directory */
    char base[VM_MAX_PATH];
    char install_dir[VM_MAX_PATH];
    char archive_path[VM_MAX_PATH];

    vm_get_base_dir(base, sizeof(base));
    int n = snprintf(install_dir, sizeof(install_dir), "%s/installs/%s/%s",
                     base, tool, version_input);
    if (n < 0 || (size_t)n >= sizeof(install_dir)) {
        /* Handle truncation */
    }
    snprintf(archive_path, sizeof(archive_path), "/tmp/vercy_%s_%s.tar.gz",
             tool, version_input);

    vm_ensure_dirs(install_dir);

    /* Download — temporarily suspend ncurses for progress output */
    def_prog_mode();
    endwin();

    printf("\n  Downloading %s %s...\n  URL: %s\n\n", tool, version_input, url);
    err = vm_curl_download(url, archive_path);

    if (err == VM_OK) {
        printf("\n  Extracting to %s...\n", install_dir);
        err = vm_extract_tarball(archive_path, install_dir);
    }

    if (err == VM_OK) {
        printf("  Creating shims...\n");
        vm_create_shims(tool);
        printf("\n  " VM_COLOR_GREEN "%s %s %s installed successfully!"
               VM_COLOR_RESET "\n", VM_SYM_CHECK, tool, version_input);
    } else {
        printf("\n  " VM_COLOR_RED "%s Installation failed."
               VM_COLOR_RESET "\n", VM_SYM_CROSS);
    }

    printf("\n  Press any key to return to TUI...\n");
    fflush(stdout);

    /* Wait for keypress */
    reset_prog_mode();
    refresh();
    getch();

    /* Clean up archive */
    unlink(archive_path);

    /* Refresh data */
    vm_tui_refresh_tools(state);

    if (err == VM_OK) {
        vm_tui_set_status(state, 1,
            "%s %s %s installed.", VM_SYM_CHECK, tool, version_input);
    } else {
        vm_tui_set_status(state, 2,
            "%s Failed to install %s %s.", VM_SYM_CROSS, tool, version_input);
    }
}


vm_error_t vm_tui_run(vm_tui_state_t *state)
{
    bool running = true;

    while (running) {
        vm_tui_render(state);

        int ch = getch();

        switch (ch) {
        /* ── Quit ──────────────────────────────────────────────── */
        case 'q':
        case 'Q':
            running = false;
            break;

        /* ── Navigate Up ───────────────────────────────────────── */
        case KEY_UP:
        case 'k': /* Vim-style */
            if (state->focused_panel == VM_TUI_PANEL_TOOLS) {
                if (state->tool_selected > 0) {
                    state->tool_selected--;
                    vm_tui_refresh_versions(state);
                }
            } else {
                if (state->version_selected > 0) {
                    state->version_selected--;
                }
            }
            break;

        /* ── Navigate Down ─────────────────────────────────────── */
        case KEY_DOWN:
        case 'j': /* Vim-style */
            if (state->focused_panel == VM_TUI_PANEL_TOOLS) {
                if (state->tool_selected < state->tool_count - 1) {
                    state->tool_selected++;
                    vm_tui_refresh_versions(state);
                }
            } else {
                if (state->version_selected < state->version_count - 1) {
                    state->version_selected++;
                }
            }
            break;

        /* ── Switch Panel ──────────────────────────────────────── */
        case '\t':       /* Tab key */
        case KEY_LEFT:
        case KEY_RIGHT:
        case 'h':        /* Vim left  */
        case 'l':        /* Vim right */
            state->focused_panel = (state->focused_panel == VM_TUI_PANEL_TOOLS)
                ? VM_TUI_PANEL_VERSIONS
                : VM_TUI_PANEL_TOOLS;
            break;

        /* ── Set Active Version ────────────────────────────────── */
        case '\n':       /* Enter key */
        case KEY_ENTER:
            if (state->focused_panel == VM_TUI_PANEL_VERSIONS) {
                handle_set_active(state);
            } else {
                /* In tools panel, Enter switches to versions panel */
                state->focused_panel = VM_TUI_PANEL_VERSIONS;
            }
            break;

        /* ── Install New Version ───────────────────────────────── */
        case 'i':
        case 'I':
            handle_install_prompt(state);
            break;

        /* ── Refresh ───────────────────────────────────────────── */
        case 'r':
        case 'R':
            vm_tui_refresh_tools(state);
            vm_tui_set_status(state, 1, "%s Data refreshed.", VM_SYM_CHECK);
            break;

        /* ── Toggle Global/Local Directory ─────────────────────── */
        case 'g':
        case 'G':
            state->use_global_dir = !state->use_global_dir;
            vm_tui_set_status(state, 1, "%s Switched to %s context.", VM_SYM_CHECK, state->use_global_dir ? "GLOBAL" : "LOCAL");
            break;

        /* ── Terminal Resize ───────────────────────────────────── */
        case KEY_RESIZE:
            getmaxyx(stdscr, state->term_rows, state->term_cols);
            if (state->term_rows < MIN_ROWS || state->term_cols < MIN_COLS) {
                vm_tui_set_status(state, 2,
                    "Terminal too small! Need %dx%d", MIN_COLS, MIN_ROWS);
            }
            break;

        /* ── Delete Version (stub — requires confirmation) ────── */
        case 'd':
        case 'D':
            vm_tui_set_status(state, 0,
                "Delete not yet implemented. Remove manually from "
                "~/.vercy/installs/");
            break;

        default:
            /* Unknown key — ignore */
            break;
        }
    }

    return VM_OK;
}


/* ══════════════════════════════════════════════════════════════════
 *  MAIN ENTRY POINT
 * ══════════════════════════════════════════════════════════════════ */

vm_error_t vm_tui_main(void)
{
    vm_tui_state_t state;

    vm_error_t err = vm_tui_init(&state);
    if (err != VM_OK) return err;

    err = vm_tui_run(&state);

    vm_tui_cleanup();
    return err;
}
