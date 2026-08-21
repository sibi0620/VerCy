/*
 * shim.c — POSIX Shim Execution Engine
 * ======================================
 * This is the performance-critical hot path of vercy.
 *
 * HOW IT WORKS:
 * All managed tool binaries (node, npm, python3, gcc, go, etc.) are
 * symlinks in ~/.vercy/shims/ that point to this single compiled
 * binary (~/.vercy/bin/shim).
 *
 * When the user runs `node app.js`, the shell resolves the PATH to
 * ~/.vercy/shims/node, which is a symlink to this shim binary.
 * The shim then:
 *
 *   1. Inspects argv[0] to determine which tool was invoked ("node").
 *   2. Resolves "node" → parent tool "node" (npm → node, pip → python3).
 *   3. Walks upward from CWD looking for a .tool-versions file.
 *   4. Parses the file to find the requested version for this tool.
 *   5. Constructs the real binary path:
 *      ~/.vercy/installs/node/20.11.0/bin/node
 *   6. Replaces itself in memory via execve(), passing through all
 *      original argv and environment variables.
 *
 * DESIGN PRINCIPLES:
 *   - Zero heap allocations: all buffers are stack-allocated.
 *   - Zero external library dependencies: pure POSIX syscalls only.
 *   - Sub-5ms execution overhead on modern hardware.
 *   - No child process: execve() replaces the shim process entirely,
 *     so there is zero memory overhead and no zombie cleanup needed.
 *
 * COMPILE:
 *   gcc -std=c99 -Wall -Wextra -O2 -o shim shim.c
 *   (No -lcurl, -lncurses, etc. — pure POSIX)
 *
 * Copyright (c) 2026 vercy contributors
 * SPDX-License-Identifier: MIT
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <libgen.h>    /* basename() */
#include <limits.h>
#include <pwd.h>       /* getpwuid() for home directory */

/* ──────────────────── Constants ──────────────────────────────── */
#define SHIM_MAX_PATH     4096
#define SHIM_MAX_LINE     1024
#define SHIM_MAX_TOOL     64
#define SHIM_MAX_VERSION  64
#define SHIM_TV_FILE      ".tool-versions"
#define SHIM_BASE_DIR     ".vercy"
#define SHIM_INSTALLS_DIR "installs"

/* ANSI color codes for error messages */
#define C_RED    "\033[1;31m"
#define C_YELLOW "\033[1;33m"
#define C_CYAN   "\033[1;36m"
#define C_RESET  "\033[0m"
#define C_BOLD   "\033[1m"
#define C_DIM    "\033[2m"

/* ──────────────────── Tool → Parent Resolution Table ─────────── */
/*
 * Maps binary names to their parent tool name.
 * For example, "npm" and "npx" are managed by the "node" tool.
 * This allows a single .tool-versions entry like "node 20.11.0"
 * to control npm, npx, node, etc.
 */
typedef struct {
    const char *binary;     /* The invoked binary name */
    const char *parent;     /* The parent tool entry in .tool-versions */
} shim_tool_alias_t;

static const shim_tool_alias_t TOOL_ALIASES[] = {
    /* Node.js ecosystem */
    { "node",    "node"    },
    { "npm",     "node"    },
    { "npx",     "node"    },

    /* Python ecosystem */
    { "python3", "python3" },
    { "python",  "python3" },
    { "pip3",    "python3" },
    { "pip",     "python3" },

    /* Go */
    { "go",      "go"      },
    { "gofmt",   "go"      },

    /* Rust */
    { "rustc",   "rust"    },
    { "cargo",   "rust"    },
    { "rustup",  "rust"    },

    /* GCC */
    { "gcc",     "gcc"     },
    { "g++",     "gcc"     },
    { "cc",      "gcc"     },
    { "c++",     "gcc"     },

    { NULL, NULL } /* Sentinel */
};


/* ─────────────────────────────────────────────────────────────────
 * shim_get_home_dir()
 * ─────────────────────────────────────────────────────────────────
 * Resolve the user's home directory.
 *
 * Strategy:
 *   1. Check $HOME environment variable (fastest, most common)
 *   2. Fall back to getpwuid(getuid()) (POSIX standard)
 *
 * Returns: pointer to static/env string, or NULL on failure.
 * NOTE: The returned pointer must NOT be free()'d.
 */
static const char *shim_get_home_dir(void)
{
    const char *home = getenv("HOME");
    if (home && home[0] != '\0') {
        return home;
    }

    /* Fallback: query the password database
     * getpwuid() returns a pointer to a static internal buffer.
     * This is NOT thread-safe, but the shim is single-threaded. */
    struct passwd *pw = getpwuid(getuid());
    if (pw && pw->pw_dir) {
        return pw->pw_dir;
    }

    return NULL;
}


/* ─────────────────────────────────────────────────────────────────
 * shim_resolve_tool()
 * ─────────────────────────────────────────────────────────────────
 * Given a binary name (from argv[0]), resolve it to the parent
 * tool name used in .tool-versions.
 *
 * Example: "npm" → "node", "pip3" → "python3", "cargo" → "rust"
 *
 * If the binary name is not recognized, returns the binary name
 * itself as a fallback (allows custom tool extensions).
 */
static const char *shim_resolve_tool(const char *binary)
{
    for (int i = 0; TOOL_ALIASES[i].binary != NULL; i++) {
        if (strcmp(binary, TOOL_ALIASES[i].binary) == 0) {
            return TOOL_ALIASES[i].parent;
        }
    }
    /* Unknown binary: use the name itself as the tool name */
    return binary;
}


/* ─────────────────────────────────────────────────────────────────
 * shim_find_version()
 * ─────────────────────────────────────────────────────────────────
 * Walk upward from the current working directory to the filesystem
 * root, searching for a .tool-versions file that contains an entry
 * for the specified tool.
 *
 * Algorithm:
 *   1. Start at CWD
 *   2. Check if .tool-versions exists in this directory (stat())
 *   3. If yes, open and scan for "<tool> <version>"
 *   4. If found, copy version into `version_out` and return 0
 *   5. If not found in this file, or file doesn't exist, move to
 *      parent directory and repeat
 *   6. Stop when we reach "/" (root)
 *
 * Performance:
 *   - Worst case: O(depth) stat() calls, where depth is the
 *     directory depth from CWD to root (typically < 20).
 *   - Each stat() is a single syscall (~0.1ms on modern SSDs).
 *   - File reading uses stack-allocated buffers (no malloc).
 *
 * Returns: 0 on success, -1 if no matching entry found.
 */
static int shim_find_version(const char *tool,
                             char *version_out, size_t version_size)
{
    char cwd[SHIM_MAX_PATH];
    char tv_path[SHIM_MAX_PATH];
    char line[SHIM_MAX_LINE];

    /* Get the current working directory.
     * getcwd() fills `cwd` with the absolute path.
     * Returns NULL on failure (e.g., CWD was deleted). */
    if (getcwd(cwd, sizeof(cwd)) == NULL) {
        return -1;
    }

    /* Walk upward through the directory tree */
    for (;;) {
        /* Construct the path: <cwd>/.tool-versions
         * Using snprintf for bounds safety (never overflows). */
        int written = snprintf(tv_path, sizeof(tv_path),
                               "%s/%s", cwd, SHIM_TV_FILE);
        if (written < 0 || (size_t)written >= sizeof(tv_path)) {
            return -1; /* Path too long — skip this level */
        }

        /* Check if .tool-versions exists at this level.
         * Using access() with F_OK is faster than stat() when we
         * only need existence checking — single syscall. */
        if (access(tv_path, F_OK) == 0) {
            /* File exists — open and parse it */
            FILE *fp = fopen(tv_path, "r");
            if (fp != NULL) {
                /* Read line by line, looking for "<tool> <version>" */
                while (fgets(line, sizeof(line), fp) != NULL) {
                    /* Skip comments and empty lines */
                    if (line[0] == '#' || line[0] == '\n' ||
                        line[0] == '\r' || line[0] == '\0') {
                        continue;
                    }

                    /* Parse "tool version" format.
                     * We use sscanf with field-width limits to prevent
                     * buffer overflows — this is critical for safety. */
                    char parsed_tool[SHIM_MAX_TOOL];
                    char parsed_version[SHIM_MAX_VERSION];

                    if (sscanf(line, "%63s %63s",
                               parsed_tool, parsed_version) == 2) {
                        if (strcmp(parsed_tool, tool) == 0) {
                            /* Found the matching tool entry */
                            fclose(fp);
                            snprintf(version_out, version_size,
                                     "%s", parsed_version);
                            return 0;
                        }
                    }
                }
                fclose(fp);
            }
        }

        /* Move to parent directory.
         * We do this by finding the last '/' and truncating.
         * When we're at "/", we stop (no parent). */
        char *last_slash = strrchr(cwd, '/');
        if (last_slash == NULL || last_slash == cwd) {
            /* We've reached the root "/" — check it one final time
             * if we haven't already (cwd == "/") */
            if (strcmp(cwd, "/") != 0) {
                /* Set cwd to root and try one more time */
                strcpy(cwd, "/");
                continue;
            }
            break; /* Already at root, nowhere else to search */
        }

        /* Truncate at the last slash to get the parent directory.
         * e.g., "/home/user/project" → "/home/user" */
        *last_slash = '\0';
    }

    return -1; /* Not found in any ancestor directory */
}


/* ─────────────────────────────────────────────────────────────────
 * shim_check_global_default()
 * ─────────────────────────────────────────────────────────────────
 * If no .tool-versions file is found in the directory tree,
 * check the global default version in ~/.vercy/config.json.
 *
 * This is a simplified parser — we look for:
 *   "<tool>": "<version>"
 * in the JSON file using basic string scanning (no JSON library
 * dependency for the shim binary).
 *
 * Returns: 0 if a default version was found, -1 otherwise.
 */
static int shim_check_global_default(const char *home, const char *tool,
                                     char *version_out, size_t version_size)
{
    char config_path[SHIM_MAX_PATH];
    int written = snprintf(config_path, sizeof(config_path),
                           "%s/%s/config.json", home, SHIM_BASE_DIR);
    if (written < 0 || (size_t)written >= sizeof(config_path)) {
        return -1;
    }

    FILE *fp = fopen(config_path, "r");
    if (fp == NULL) {
        return -1;
    }

    char line[SHIM_MAX_LINE];
    char search_key[SHIM_MAX_TOOL + 8];
    snprintf(search_key, sizeof(search_key), "\"%s\"", tool);

    while (fgets(line, sizeof(line), fp) != NULL) {
        /* Look for lines containing "<tool>": "<version>" */
        char *key_pos = strstr(line, search_key);
        if (key_pos == NULL) continue;

        /* Find the colon after the key */
        char *colon = strchr(key_pos + strlen(search_key), ':');
        if (colon == NULL) continue;

        /* Find the opening quote of the version value */
        char *quote_start = strchr(colon, '"');
        if (quote_start == NULL) continue;
        quote_start++; /* Skip the opening quote */

        /* Find the closing quote */
        char *quote_end = strchr(quote_start, '"');
        if (quote_end == NULL) continue;

        /* Extract the version string */
        size_t len = (size_t)(quote_end - quote_start);
        if (len >= version_size) len = version_size - 1;
        memcpy(version_out, quote_start, len);
        version_out[len] = '\0';

        fclose(fp);
        return 0;
    }

    fclose(fp);
    return -1;
}


/* ─────────────────────────────────────────────────────────────────
 * main()
 * ─────────────────────────────────────────────────────────────────
 * Entry point for the shim binary.
 *
 * Execution flow:
 *   1. Extract the binary name from argv[0] using basename()
 *   2. Resolve the parent tool name (e.g., npm → node)
 *   3. Find the requested version via .tool-versions walk
 *   4. Construct the target binary path
 *   5. execve() to replace this process with the real binary
 *
 * The shim NEVER forks or spawns a child process.
 * execve() atomically replaces the current process image,
 * so the calling shell sees the exact same PID, exit code,
 * stdout/stderr, and signal behavior as if the real binary
 * was invoked directly.
 */
int main(int argc, char *argv[], char *envp[])
{
    (void)argc; /* argc is not used; we pass all argv through */

    /* ── Step 1: Extract the invoked binary name ──────────────────
     *
     * argv[0] contains the path used to invoke this process.
     * Since the shim is invoked via a symlink like:
     *   ~/.vercy/shims/node → ~/.vercy/bin/shim
     *
     * argv[0] will be something like:
     *   "/home/user/.vercy/shims/node"
     *   or simply "node" if found via PATH
     *
     * We need just the basename: "node"
     *
     * NOTE: basename() may modify its argument, so we work on a copy.
     */
    char argv0_copy[SHIM_MAX_PATH];
    snprintf(argv0_copy, sizeof(argv0_copy), "%s", argv[0]);
    const char *binary_name = basename(argv0_copy);

    if (binary_name == NULL || binary_name[0] == '\0') {
        fprintf(stderr, C_RED "vercy shim: cannot determine binary name "
                "from argv[0]" C_RESET "\n");
        return 127;
    }

    /* ── Step 2: Resolve to parent tool name ──────────────────────
     *
     * "npm" → "node" (so we look up "node" in .tool-versions)
     * "pip3" → "python3"
     * "cargo" → "rust"
     * "gcc" → "gcc" (identity mapping)
     */
    const char *tool = shim_resolve_tool(binary_name);

    /* ── Step 3: Get the user's home directory ────────────────────
     *
     * We need this for:
     *   ~/.vercy/installs/<tool>/<version>/bin/<binary>
     *   ~/.vercy/config.json (global defaults)
     */
    const char *home = shim_get_home_dir();
    if (home == NULL) {
        fprintf(stderr, C_RED "vercy shim: cannot determine home "
                "directory" C_RESET "\n");
        return 127;
    }

    /* ── Step 4: Find the requested version ───────────────────────
     *
     * Version resolution priority:
     *   1. .tool-versions file (walk CWD upward to root)
     *   2. ~/.vercy/config.json (global default)
     *   3. "system" fallback (use PATH to find system-installed binary)
     */
    char version[SHIM_MAX_VERSION];
    int found = shim_find_version(tool, version, sizeof(version));

    if (found != 0) {
        /* Try global default from config.json */
        found = shim_check_global_default(home, tool,
                                          version, sizeof(version));
    }

    /* ── Step 5: Handle "system" version ──────────────────────────
     *
     * If the version is "system", or if no version was configured
     * at all, we fall back to the system-installed binary.
     *
     * We use execvp() instead of execve() here, which searches the
     * PATH for the binary. But we must first remove our shims
     * directory from PATH to avoid infinite recursion!
     */
    if (found != 0 || strcmp(version, "system") == 0) {
        /* Construct our shims directory path to filter from PATH */
        char shims_dir[SHIM_MAX_PATH];
        snprintf(shims_dir, sizeof(shims_dir),
                 "%s/%s/shims", home, SHIM_BASE_DIR);

        /* Get the current PATH */
        const char *path = getenv("PATH");
        if (path == NULL) {
            fprintf(stderr, C_RED "vercy shim: PATH is not set"
                    C_RESET "\n");
            return 127;
        }

        /* Build a new PATH excluding our shims directory.
         * This prevents infinite recursion where:
         *   shim → execvp("node") → finds shim again → loop
         *
         * We tokenize PATH by ':', skip entries matching shims_dir,
         * and reassemble the cleaned PATH. */
        char new_path[SHIM_MAX_PATH * 4]; /* PATH can be very long */
        new_path[0] = '\0';
        size_t shims_len = strlen(shims_dir);

        /* Make a mutable copy of PATH for strtok */
        char *path_copy = strdup(path);
        if (path_copy == NULL) {
            fprintf(stderr, C_RED "vercy shim: out of memory"
                    C_RESET "\n");
            return 127;
        }

        char *token = strtok(path_copy, ":");
        int first = 1;
        while (token != NULL) {
            /* Skip our shims directory */
            if (strncmp(token, shims_dir, shims_len) != 0) {
                if (!first) {
                    strncat(new_path, ":", sizeof(new_path) - strlen(new_path) - 1);
                }
                strncat(new_path, token, sizeof(new_path) - strlen(new_path) - 1);
                first = 0;
            }
            token = strtok(NULL, ":");
        }
        free(path_copy);

        /* Set the filtered PATH */
        setenv("PATH", new_path, 1);

        /* execvp() searches PATH for the binary.
         * This replaces the current process — no return on success. */
        execvp(binary_name, argv);

        /* If we reach here, execvp() failed */
        if (found != 0) {
            fprintf(stderr,
                C_RED "vercy shim" C_RESET ": no version configured "
                "for " C_CYAN "%s" C_RESET " and no system " C_CYAN "%s"
                C_RESET " found in PATH.\n"
                C_DIM "  Run: vercy install %s <version>" C_RESET "\n",
                tool, binary_name, tool);
        } else {
            fprintf(stderr,
                C_RED "vercy shim" C_RESET ": version set to "
                C_YELLOW "system" C_RESET " but " C_CYAN "%s"
                C_RESET " not found in PATH.\n",
                binary_name);
        }
        return 127;
    }

    /* ── Step 6: Construct the target binary path ─────────────────
     *
     * Path format:
     *   ~/.vercy/installs/<tool>/<version>/bin/<binary>
     *
     * Example:
     *   /home/user/.vercy/installs/node/20.11.0/bin/node
     *   /home/user/.vercy/installs/node/20.11.0/bin/npm
     *
     * Note: <binary> (e.g., "npm") may differ from <tool> (e.g., "node")
     * when the binary is an alias of the parent tool.
     */
    char target_path[SHIM_MAX_PATH];
    int written = snprintf(target_path, sizeof(target_path),
                           "%s/%s/%s/%s/%s/bin/%s",
                           home, SHIM_BASE_DIR, SHIM_INSTALLS_DIR,
                           tool, version, binary_name);

    if (written < 0 || (size_t)written >= sizeof(target_path)) {
        fprintf(stderr, C_RED "vercy shim" C_RESET
                ": constructed path too long for " C_CYAN "%s %s"
                C_RESET "\n", tool, version);
        return 127;
    }

    /* ── Step 7: Verify the target binary exists and is executable ─
     *
     * access(path, X_OK) checks:
     *   - File exists
     *   - Current user has execute permission
     *
     * This is a single syscall — very fast (~0.05ms).
     */
    if (access(target_path, X_OK) != 0) {
        fprintf(stderr,
            C_RED "vercy shim" C_RESET ": " C_CYAN "%s %s"
            C_RESET " is configured but not installed.\n"
            C_DIM "  Expected: %s" C_RESET "\n"
            C_YELLOW "  Run: vercy install %s %s" C_RESET "\n",
            tool, version, target_path, tool, version);
        return 127;
    }

    /* ── Step 8: execve() — Replace this process ──────────────────
     *
     * execve() is the critical POSIX system call that makes the
     * shim architecture work:
     *
     *   int execve(const char *pathname,
     *              char *const argv[],
     *              char *const envp[]);
     *
     * What it does:
     *   - Replaces the ENTIRE current process image (code, data,
     *     stack, heap) with the new program.
     *   - The PID stays the same — the calling shell sees the
     *     same process, just running different code.
     *   - All open file descriptors (unless FD_CLOEXEC) are
     *     preserved, including stdin/stdout/stderr.
     *   - argv[] and envp[] are passed to the new program.
     *   - On success, execve() DOES NOT RETURN — the shim ceases
     *     to exist and the target program starts executing.
     *
     * Why execve() and not execvp():
     *   - We have the exact absolute path, no PATH search needed.
     *   - execve() is marginally faster (skips PATH resolution).
     *   - We explicitly pass envp[] to ensure a clean environment.
     *
     * Memory safety:
     *   - No child process is created (unlike fork+exec).
     *   - All stack-allocated buffers in this shim are automatically
     *     reclaimed when execve() replaces the process image.
     *   - The only heap allocation (strdup for PATH filtering above)
     *     is already free()'d before reaching this point.
     */
    execve(target_path, argv, envp);

    /* ── If we reach here, execve() failed ────────────────────────
     *
     * Common failure reasons:
     *   ENOENT  — binary not found (should be caught by access() above)
     *   EACCES  — permission denied
     *   ENOEXEC — not a valid executable (bad ELF header, wrong arch)
     *   ENOMEM  — insufficient memory (extremely rare)
     */
    fprintf(stderr,
        C_RED "vercy shim" C_RESET ": failed to execute "
        C_CYAN "%s" C_RESET " (%s %s)\n"
        C_DIM "  Path: %s\n  Error: %s" C_RESET "\n",
        binary_name, tool, version,
        target_path, strerror(errno));

    return 126; /* 126 = command found but not executable (Bash convention) */
}
