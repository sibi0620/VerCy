/*
 * vercy.h — Central Header for vercy
 * ==========================================
 * Shared type definitions, constants, macros, and error codes
 * used across all modules of the vercy toolchain version manager.
 *
 * Copyright (c) 2026 vercy contributors
 * SPDX-License-Identifier: MIT
 */

#ifndef VERCY_H
#define VERCY_H

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <limits.h>
#include <stdbool.h>

/* ──────────────────────────── Version ──────────────────────────── */
#define VM_VERSION_MAJOR  1
#define VM_VERSION_MINOR  0
#define VM_VERSION_PATCH  0
#define VM_VERSION_STRING "1.0.0"

/* ──────────────────────────── Path Constants ──────────────────── */
#define VM_BASE_DIR       ".vercy"
#define VM_BIN_DIR        "bin"
#define VM_SHIMS_DIR      "shims"
#define VM_INSTALLS_DIR   "installs"
#define VM_CONFIG_FILE    "config.json"
#define VM_TOOL_VERSIONS  ".tool-versions"

/* ──────────────────────────── Buffer Limits ──────────────────── */
#define VM_MAX_PATH       4096
#define VM_MAX_LINE       1024
#define VM_MAX_TOOL_NAME  64
#define VM_MAX_VERSION    64
#define VM_MAX_TOOLS      32
#define VM_MAX_VERSIONS   128
#define VM_MAX_URL        2048
#define VM_MAX_RESPONSE   (1024 * 1024)  /* 1 MB max AI response */

/* ──────────────────────────── ANSI Colors ─────────────────────── */
#define VM_COLOR_RESET    "\033[0m"
#define VM_COLOR_RED      "\033[1;31m"
#define VM_COLOR_GREEN    "\033[1;32m"
#define VM_COLOR_YELLOW   "\033[1;33m"
#define VM_COLOR_BLUE     "\033[1;34m"
#define VM_COLOR_MAGENTA  "\033[1;35m"
#define VM_COLOR_CYAN     "\033[1;36m"
#define VM_COLOR_WHITE    "\033[1;37m"
#define VM_COLOR_DIM      "\033[2m"
#define VM_COLOR_BOLD     "\033[1m"

/* ──────────────────────────── Symbols ─────────────────────────── */
#define VM_SYM_CHECK      "✓"
#define VM_SYM_CROSS      "✗"
#define VM_SYM_ARROW      "→"
#define VM_SYM_STAR       "★"
#define VM_SYM_WARN       "⚠"
#define VM_SYM_INFO       "ℹ"
#define VM_SYM_BULLET     "▸"

/* ──────────────────────────── Error Codes ─────────────────────── */
typedef enum {
    VM_OK             =  0,
    VM_ERR_NOT_FOUND  = -1,   /* Tool/version/file not found           */
    VM_ERR_IO         = -2,   /* File I/O error                        */
    VM_ERR_NETWORK    = -3,   /* Network/download failure              */
    VM_ERR_EXTRACT    = -4,   /* Archive extraction failure            */
    VM_ERR_PARSE      = -5,   /* Config/JSON parse error               */
    VM_ERR_MEMORY     = -6,   /* Memory allocation failure             */
    VM_ERR_EXEC       = -7,   /* execve/execvp failure                 */
    VM_ERR_ARGS       = -8,   /* Invalid command-line arguments        */
    VM_ERR_PERMISSION = -9,   /* Permission denied                     */
    VM_ERR_EXISTS     = -10,  /* Already exists (e.g., version)        */
    VM_ERR_AI         = -11   /* AI API error                          */
} vm_error_t;

/* ──────────────────────────── Log Levels ──────────────────────── */
typedef enum {
    VM_LOG_DEBUG = 0,
    VM_LOG_INFO  = 1,
    VM_LOG_WARN  = 2,
    VM_LOG_ERROR = 3
} vm_log_level_t;

/* ──────────────────────────── Supported Tools ─────────────────── */
typedef enum {
    VM_TOOL_NODE   = 0,
    VM_TOOL_PYTHON = 1,
    VM_TOOL_GO     = 2,
    VM_TOOL_RUST   = 3,
    VM_TOOL_GCC    = 4,
    VM_TOOL_MAKE   = 5,
    VM_TOOL_COUNT  = 6   /* Sentinel: total number of supported tools */
} vm_tool_id_t;

/* ──────────────────────────── Data Structures ─────────────────── */

/*
 * Represents a single <tool> <version> entry from .tool-versions
 */
typedef struct {
    char tool[VM_MAX_TOOL_NAME];
    char version[VM_MAX_VERSION];
} vm_tool_version_t;

/*
 * Holds the parsed contents of a .tool-versions file
 */
typedef struct {
    vm_tool_version_t entries[VM_MAX_TOOLS];
    int               count;
    char              filepath[VM_MAX_PATH]; /* Where the file was found */
} vm_tool_versions_t;

/*
 * Dynamic buffer for libcurl HTTP responses
 */
typedef struct {
    char   *data;    /* Heap-allocated response body */
    size_t  size;    /* Current size in bytes         */
    size_t  cap;     /* Allocated capacity            */
} vm_curl_response_t;

/*
 * AI configuration
 */
typedef struct {
    char api_key[256];
    char model[128];
    char endpoint[VM_MAX_URL];
    bool use_ollama;  /* true = Ollama local, false = OpenAI */
} vm_ai_config_t;

/*
 * Tool metadata entry (canonical names, binary names, etc.)
 */
typedef struct {
    const char *name;        /* Canonical name: "node", "python3", "go", etc. */
    const char *display;     /* Display name: "Node.js", "Python", etc.       */
    const char *binaries[8]; /* Associated binaries: {"node","npm","npx",NULL} */
} vm_tool_meta_t;

/* ──────────────────────────── Tool Metadata Table ─────────────── */
static const vm_tool_meta_t VM_TOOLS[VM_TOOL_COUNT] = {
    [VM_TOOL_NODE]   = { "node",    "Node.js", { "node", "npm", "npx", NULL } },
    [VM_TOOL_PYTHON] = { "python3", "Python",  { "python3", "python", "pip3", "pip", NULL } },
    [VM_TOOL_GO]     = { "go",      "Go",      { "go", "gofmt", NULL } },
    [VM_TOOL_RUST]   = { "rust",    "Rust",    { "rustc", "cargo", "rustup", NULL } },
    [VM_TOOL_GCC]    = { "gcc",     "GCC",     { "gcc", "g++", "cc", "c++", NULL } },
    [VM_TOOL_MAKE]   = { "make",    "Make",    { "make", "gmake", NULL } }
};

/* ──────────────────────────── Utility Macros ──────────────────── */

/* Safe snprintf that always NUL-terminates */
#define VM_SNPRINTF(buf, fmt, ...) \
    snprintf((buf), sizeof(buf), (fmt), ##__VA_ARGS__)

/* Log macros */
#define VM_DEBUG(fmt, ...) vm_log(VM_LOG_DEBUG, __FILE__, __LINE__, fmt, ##__VA_ARGS__)
#define VM_INFO(fmt, ...)  vm_log(VM_LOG_INFO,  __FILE__, __LINE__, fmt, ##__VA_ARGS__)
#define VM_WARN(fmt, ...)  vm_log(VM_LOG_WARN,  __FILE__, __LINE__, fmt, ##__VA_ARGS__)
#define VM_ERROR(fmt, ...) vm_log(VM_LOG_ERROR, __FILE__, __LINE__, fmt, ##__VA_ARGS__)

/* Logging function prototype (defined in utils.c) */
void vm_log(vm_log_level_t level, const char *file, int line,
            const char *fmt, ...) __attribute__((format(printf, 4, 5)));

#endif /* VERCY_H */
