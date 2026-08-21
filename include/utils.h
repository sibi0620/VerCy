/*
 * utils.h — Utility Function Prototypes
 * =======================================
 * File I/O, path manipulation, HTTP downloads, archive extraction,
 * and .tool-versions parsing utilities.
 */

#ifndef UTILS_H
#define UTILS_H

#include "vercy.h"

/* ──────────────────── Path & Directory Utilities ──────────────── */

/*
 * Get the base directory path: ~/.vercy/
 * Returns VM_OK on success, fills `out` with the path.
 */
vm_error_t vm_get_base_dir(char *out, size_t out_size);

/*
 * Join two path components safely with bounds checking.
 * e.g., vm_path_join(out, sizeof(out), "/home/user", ".vercy")
 */
vm_error_t vm_path_join(char *out, size_t out_size,
                        const char *base, const char *component);

/*
 * Recursively create directories (equivalent to mkdir -p).
 * Returns VM_OK on success or if directory already exists.
 */
vm_error_t vm_ensure_dirs(const char *path);

/*
 * Ensure the entire ~/.vercy/ directory tree exists.
 * Creates bin/, shims/, installs/ subdirectories.
 */
vm_error_t vm_ensure_base_dirs(void);

/* ──────────────────── .tool-versions Parsing ──────────────────── */

/*
 * Search upward from `start_dir` (or CWD if NULL) for a .tool-versions file.
 * Fills `found_path` with the absolute path to the file.
 * Returns VM_OK if found, VM_ERR_NOT_FOUND otherwise.
 */
vm_error_t vm_find_tool_versions(const char *start_dir,
                                 char *found_path, size_t path_size);

/*
 * Parse a .tool-versions file into a vm_tool_versions_t struct.
 * Returns VM_OK on success.
 */
vm_error_t vm_read_tool_versions(const char *filepath,
                                 vm_tool_versions_t *out);

/*
 * Write/update a .tool-versions file atomically.
 * If the file exists, updates the entry for `tool`; otherwise appends.
 * Uses write-to-tmp + rename for crash safety.
 */
vm_error_t vm_write_tool_versions(const char *filepath,
                                  const char *tool, const char *version);

/*
 * Look up a specific tool's version in a parsed .tool-versions struct.
 * Returns pointer to the version string, or NULL if not found.
 */
const char *vm_lookup_version(const vm_tool_versions_t *tv,
                              const char *tool);

/* ──────────────────── Tool Metadata Helpers ───────────────────── */

/*
 * Resolve a binary name (e.g., "npm") to its parent tool name (e.g., "node").
 * Returns the canonical tool name, or NULL if not recognized.
 */
const char *vm_resolve_tool_name(const char *binary_name);

/*
 * Get the tool metadata entry for a given tool name.
 * Returns pointer to the vm_tool_meta_t, or NULL if not found.
 */
const vm_tool_meta_t *vm_get_tool_meta(const char *tool_name);

/*
 * Get the tool ID enum value for a given tool name.
 * Returns -1 if not found.
 */
int vm_get_tool_id(const char *tool_name);

/* ──────────────────── Installed Version Listing ──────────────── */

/*
 * List all installed versions of a tool.
 * Fills `versions` array (max `max_versions` entries).
 * Returns the number of versions found, or -1 on error.
 */
int vm_list_installed_versions(const char *tool,
                               char versions[][VM_MAX_VERSION],
                               int max_versions);

/*
 * List all installed tools.
 * Fills `tools` array (max `max_tools` entries).
 * Returns the number of tools found, or -1 on error.
 */
int vm_list_installed_tools(char tools[][VM_MAX_TOOL_NAME],
                            int max_tools);

/* ──────────────────── HTTP / Download Utilities ───────────────── */

/*
 * Initialize a curl response buffer.
 */
void vm_curl_response_init(vm_curl_response_t *resp);

/*
 * Free a curl response buffer.
 */
void vm_curl_response_free(vm_curl_response_t *resp);

/*
 * Download a file from `url` to `dest_path` with a progress bar.
 * Returns VM_OK on success, VM_ERR_NETWORK on failure.
 */
vm_error_t vm_curl_download(const char *url, const char *dest_path);

/*
 * POST JSON data to a URL, receive response in `resp`.
 * `headers` is a NULL-terminated array of "Header: Value" strings.
 * Returns VM_OK on success.
 */
vm_error_t vm_curl_post_json(const char *url, const char *json_body,
                             const char *const *headers,
                             vm_curl_response_t *resp);

/* ──────────────────── Archive Extraction ─────────────────────── */

/*
 * Extract a .tar.gz archive to the specified directory.
 * Strips the first path component (like tar --strip-components=1).
 * Returns VM_OK on success, VM_ERR_EXTRACT on failure.
 */
vm_error_t vm_extract_tarball(const char *archive_path,
                              const char *dest_dir);

/* ──────────────────── Download URL Resolution ────────────────── */

/*
 * Build the download URL for a given tool + version + platform.
 * Fills `url_out` with the constructed URL.
 * Returns VM_OK on success.
 */
vm_error_t vm_get_download_url(const char *tool, const char *version,
                               char *url_out, size_t url_size);

/* ──────────────────── Shim Management ────────────────────────── */

/*
 * Create symlinks in ~/.vercy/shims/ for all binaries of a tool.
 * Each symlink points to ~/.vercy/bin/shim.
 */
vm_error_t vm_create_shims(const char *tool);

/* ──────────────────── Miscellaneous ──────────────────────────── */

/*
 * Check if a file exists and is executable.
 */
bool vm_file_executable(const char *path);

/*
 * Check if a file or directory exists.
 */
bool vm_file_exists(const char *path);

/*
 * Check if path is a directory.
 */
bool vm_is_directory(const char *path);

/*
 * Read an entire file into a heap-allocated string.
 * Caller must free() the returned pointer.
 * Returns NULL on error.
 */
char *vm_read_file(const char *path);

/*
 * Trim leading and trailing whitespace in-place.
 */
void vm_trim(char *str);

#endif /* UTILS_H */
