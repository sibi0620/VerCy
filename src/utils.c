/*
 * utils.c — Shared Utilities Module
 * ===================================
 * File I/O, path manipulation, .tool-versions parsing, libcurl
 * download helpers, libarchive extraction, and shim management.
 *
 * Copyright (c) 2026 vercy contributors
 * SPDX-License-Identifier: MIT
 */

#define _POSIX_C_SOURCE 200809L

#include "vercy.h"
#include "utils.h"

#include <stdarg.h>
#include <time.h>
#include <pwd.h>
#include <fcntl.h>
#include <libgen.h>

#include <curl/curl.h>
#include <archive.h>
#include <archive_entry.h>


/* ══════════════════════════════════════════════════════════════════
 *  LOGGING
 * ══════════════════════════════════════════════════════════════════ */

static vm_log_level_t g_log_level = VM_LOG_INFO;

void vm_log(vm_log_level_t level, const char *file, int line,
            const char *fmt, ...)
{
    if (level < g_log_level) return;

    const char *level_str;
    const char *color;

    switch (level) {
        case VM_LOG_DEBUG: level_str = "DEBUG"; color = VM_COLOR_DIM;    break;
        case VM_LOG_INFO:  level_str = "INFO";  color = VM_COLOR_CYAN;   break;
        case VM_LOG_WARN:  level_str = "WARN";  color = VM_COLOR_YELLOW; break;
        case VM_LOG_ERROR: level_str = "ERROR"; color = VM_COLOR_RED;    break;
        default:           level_str = "?";     color = VM_COLOR_RESET;  break;
    }

    /* Extract basename from file path for compact logging */
    const char *base = strrchr(file, '/');
    base = base ? base + 1 : file;

    fprintf(stderr, "%s[%s]%s %s:%d: ", color, level_str, VM_COLOR_RESET,
            base, line);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);

    fprintf(stderr, "\n");
}


/* ══════════════════════════════════════════════════════════════════
 *  PATH & DIRECTORY UTILITIES
 * ══════════════════════════════════════════════════════════════════ */

vm_error_t vm_get_base_dir(char *out, size_t out_size)
{
    const char *home = getenv("HOME");
    if (!home || home[0] == '\0') {
        struct passwd *pw = getpwuid(getuid());
        if (!pw || !pw->pw_dir) {
            VM_ERROR("%s", "cannot determine home directory");
            return VM_ERR_IO;
        }
        home = pw->pw_dir;
    }

    int written = snprintf(out, out_size, "%s/%s", home, VM_BASE_DIR);
    if (written < 0 || (size_t)written >= out_size) {
        VM_ERROR("%s", "base directory path too long");
        return VM_ERR_IO;
    }

    return VM_OK;
}


vm_error_t vm_path_join(char *out, size_t out_size,
                        const char *base, const char *component)
{
    int written = snprintf(out, out_size, "%s/%s", base, component);
    if (written < 0 || (size_t)written >= out_size) {
        return VM_ERR_IO;
    }
    return VM_OK;
}


/*
 * Recursive mkdir implementation (equivalent to mkdir -p).
 * Creates all missing directories in the path.
 */
vm_error_t vm_ensure_dirs(const char *path)
{
    char tmp[VM_MAX_PATH];
    snprintf(tmp, sizeof(tmp), "%s", path);

    size_t len = strlen(tmp);
    /* Remove trailing slash if present */
    if (len > 0 && tmp[len - 1] == '/') {
        tmp[len - 1] = '\0';
    }

    /* Walk through the path, creating directories at each '/' */
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
                VM_ERROR("mkdir(%s): %s", tmp, strerror(errno));
                return VM_ERR_IO;
            }
            *p = '/';
        }
    }

    /* Create the final directory */
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
        VM_ERROR("mkdir(%s): %s", tmp, strerror(errno));
        return VM_ERR_IO;
    }

    return VM_OK;
}


vm_error_t vm_ensure_base_dirs(void)
{
    char base[VM_MAX_PATH];
    vm_error_t err = vm_get_base_dir(base, sizeof(base));
    if (err != VM_OK) return err;

    const char *subdirs[] = { "bin", "shims", "installs", NULL };

    for (int i = 0; subdirs[i] != NULL; i++) {
        char path[VM_MAX_PATH];
        err = vm_path_join(path, sizeof(path), base, subdirs[i]);
        if (err != VM_OK) return err;

        err = vm_ensure_dirs(path);
        if (err != VM_OK) return err;
    }

    return VM_OK;
}


/* ══════════════════════════════════════════════════════════════════
 *  FILE UTILITIES
 * ══════════════════════════════════════════════════════════════════ */

bool vm_file_exists(const char *path)
{
    return access(path, F_OK) == 0;
}

bool vm_file_executable(const char *path)
{
    return access(path, X_OK) == 0;
}

bool vm_is_directory(const char *path)
{
    struct stat st;
    return (stat(path, &st) == 0 && S_ISDIR(st.st_mode));
}


char *vm_read_file(const char *path)
{
    FILE *fp = fopen(path, "r");
    if (!fp) return NULL;

    /* Get file size */
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    if (size < 0 || size > VM_MAX_RESPONSE) {
        fclose(fp);
        return NULL;
    }

    char *buf = malloc((size_t)size + 1);
    if (!buf) {
        fclose(fp);
        return NULL;
    }

    size_t read_bytes = fread(buf, 1, (size_t)size, fp);
    buf[read_bytes] = '\0';
    fclose(fp);
    return buf;
}


void vm_trim(char *str)
{
    if (!str) return;

    /* Trim leading whitespace */
    char *start = str;
    while (*start == ' ' || *start == '\t' ||
           *start == '\n' || *start == '\r') {
        start++;
    }

    /* Trim trailing whitespace */
    char *end = start + strlen(start) - 1;
    while (end > start && (*end == ' ' || *end == '\t' ||
                           *end == '\n' || *end == '\r')) {
        end--;
    }
    *(end + 1) = '\0';

    /* Shift to beginning if needed */
    if (start != str) {
        memmove(str, start, strlen(start) + 1);
    }
}


/* ══════════════════════════════════════════════════════════════════
 *  .tool-versions PARSING
 * ══════════════════════════════════════════════════════════════════ */

vm_error_t vm_find_tool_versions(const char *start_dir,
                                 char *found_path, size_t path_size)
{
    char cwd[VM_MAX_PATH];

    if (start_dir) {
        snprintf(cwd, sizeof(cwd), "%s", start_dir);
    } else {
        if (getcwd(cwd, sizeof(cwd)) == NULL) {
            return VM_ERR_IO;
        }
    }

    for (;;) {
        char tv_path[VM_MAX_PATH];
        int n = snprintf(tv_path, sizeof(tv_path), "%s/%s", cwd, VM_TOOL_VERSIONS);
        if (n < 0 || (size_t)n >= sizeof(tv_path)) {
            continue; /* Skip if truncated */
        }

        if (access(tv_path, F_OK) == 0) {
            snprintf(found_path, path_size, "%s", tv_path);
            return VM_OK;
        }

        /* Move to parent */
        char *last_slash = strrchr(cwd, '/');
        if (last_slash == NULL || last_slash == cwd) {
            if (strcmp(cwd, "/") != 0) {
                strcpy(cwd, "/");
                continue;
            }
            break;
        }
        *last_slash = '\0';
    }

    return VM_ERR_NOT_FOUND;
}


vm_error_t vm_read_tool_versions(const char *filepath,
                                 vm_tool_versions_t *out)
{
    memset(out, 0, sizeof(*out));
    snprintf(out->filepath, sizeof(out->filepath), "%s", filepath);

    FILE *fp = fopen(filepath, "r");
    if (!fp) {
        return VM_ERR_IO;
    }

    char line[VM_MAX_LINE];
    while (fgets(line, sizeof(line), fp) != NULL &&
           out->count < VM_MAX_TOOLS) {
        /* Skip comments and blank lines */
        if (line[0] == '#' || line[0] == '\n' ||
            line[0] == '\r' || line[0] == '\0') {
            continue;
        }

        vm_tool_version_t *entry = &out->entries[out->count];
        if (sscanf(line, "%63s %63s",
                   entry->tool, entry->version) == 2) {
            out->count++;
        }
    }

    fclose(fp);
    return VM_OK;
}


vm_error_t vm_write_tool_versions(const char *filepath,
                                  const char *tool, const char *version)
{
    /* Read existing entries (if file exists) */
    vm_tool_versions_t tv;
    memset(&tv, 0, sizeof(tv));

    FILE *fp = fopen(filepath, "r");
    if (fp) {
        char line[VM_MAX_LINE];
        while (fgets(line, sizeof(line), fp) != NULL &&
               tv.count < VM_MAX_TOOLS) {
            if (line[0] == '#' || line[0] == '\n' ||
                line[0] == '\r' || line[0] == '\0') {
                continue;
            }
            vm_tool_version_t *entry = &tv.entries[tv.count];
            if (sscanf(line, "%63s %63s",
                       entry->tool, entry->version) == 2) {
                tv.count++;
            }
        }
        fclose(fp);
    }

    /* Update or add the entry */
    bool found = false;
    for (int i = 0; i < tv.count; i++) {
        if (strcmp(tv.entries[i].tool, tool) == 0) {
            snprintf(tv.entries[i].version,
                     sizeof(tv.entries[i].version), "%s", version);
            found = true;
            break;
        }
    }

    if (!found && tv.count < VM_MAX_TOOLS) {
        vm_tool_version_t *entry = &tv.entries[tv.count];
        snprintf(entry->tool, sizeof(entry->tool), "%s", tool);
        snprintf(entry->version, sizeof(entry->version), "%s", version);
        tv.count++;
    }

    /* Write atomically: write to temp file, then rename.
     * This prevents corruption if the process is interrupted. */
    char tmp_path[VM_MAX_PATH];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", filepath);

    fp = fopen(tmp_path, "w");
    if (!fp) {
        VM_ERROR("cannot write to %s: %s", tmp_path, strerror(errno));
        return VM_ERR_IO;
    }

    for (int i = 0; i < tv.count; i++) {
        fprintf(fp, "%s %s\n", tv.entries[i].tool, tv.entries[i].version);
    }

    fclose(fp);

    /* Atomic rename: on POSIX, rename() is atomic within the same filesystem */
    if (rename(tmp_path, filepath) != 0) {
        VM_ERROR("rename(%s → %s): %s",
                 tmp_path, filepath, strerror(errno));
        unlink(tmp_path);
        return VM_ERR_IO;
    }

    return VM_OK;
}


const char *vm_lookup_version(const vm_tool_versions_t *tv,
                              const char *tool)
{
    for (int i = 0; i < tv->count; i++) {
        if (strcmp(tv->entries[i].tool, tool) == 0) {
            return tv->entries[i].version;
        }
    }
    return NULL;
}


/* ══════════════════════════════════════════════════════════════════
 *  TOOL METADATA HELPERS
 * ══════════════════════════════════════════════════════════════════ */

const char *vm_resolve_tool_name(const char *binary_name)
{
    for (int i = 0; i < VM_TOOL_COUNT; i++) {
        for (int j = 0; VM_TOOLS[i].binaries[j] != NULL; j++) {
            if (strcmp(binary_name, VM_TOOLS[i].binaries[j]) == 0) {
                return VM_TOOLS[i].name;
            }
        }
    }
    return NULL;
}


const vm_tool_meta_t *vm_get_tool_meta(const char *tool_name)
{
    for (int i = 0; i < VM_TOOL_COUNT; i++) {
        if (strcmp(tool_name, VM_TOOLS[i].name) == 0) {
            return &VM_TOOLS[i];
        }
    }
    return NULL;
}


int vm_get_tool_id(const char *tool_name)
{
    for (int i = 0; i < VM_TOOL_COUNT; i++) {
        if (strcmp(tool_name, VM_TOOLS[i].name) == 0) {
            return i;
        }
    }
    return -1;
}


/* ══════════════════════════════════════════════════════════════════
 *  INSTALLED VERSION LISTING
 * ══════════════════════════════════════════════════════════════════ */

int vm_list_installed_tools(char tools[][VM_MAX_TOOL_NAME], int max_tools)
{
    char base[VM_MAX_PATH];
    char installs_dir[VM_MAX_PATH];

    if (vm_get_base_dir(base, sizeof(base)) != VM_OK) return -1;
    if (vm_path_join(installs_dir, sizeof(installs_dir),
                     base, VM_INSTALLS_DIR) != VM_OK) return -1;

    DIR *dir = opendir(installs_dir);
    if (!dir) return 0; /* No installs directory = no tools */

    int count = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL && count < max_tools) {
        /* Skip . and .. */
        if (entry->d_name[0] == '.') continue;

        /* Only include directories */
        char tool_path[VM_MAX_PATH];
        int n = snprintf(tool_path, sizeof(tool_path), "%s/%s",
                         installs_dir, entry->d_name);
        if (n < 0 || (size_t)n >= sizeof(tool_path)) continue;
        if (!vm_is_directory(tool_path)) continue;

        n = snprintf(tools[count], VM_MAX_TOOL_NAME, "%s", entry->d_name);
        if (n < 0 || (size_t)n >= VM_MAX_TOOL_NAME) continue;
        count++;
    }

    closedir(dir);
    return count;
}


int vm_list_installed_versions(const char *tool,
                               char versions[][VM_MAX_VERSION],
                               int max_versions)
{
    char base[VM_MAX_PATH];
    char tool_dir[VM_MAX_PATH];

    if (vm_get_base_dir(base, sizeof(base)) != VM_OK) return -1;

    int written = snprintf(tool_dir, sizeof(tool_dir), "%s/%s/%s",
                           base, VM_INSTALLS_DIR, tool);
    if (written < 0 || (size_t)written >= sizeof(tool_dir)) return -1;

    DIR *dir = opendir(tool_dir);
    if (!dir) return 0;

    int count = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL && count < max_versions) {
        if (entry->d_name[0] == '.') continue;

        char ver_path[VM_MAX_PATH];
        int n = snprintf(ver_path, sizeof(ver_path), "%s/%s",
                         tool_dir, entry->d_name);
        if (n < 0 || (size_t)n >= sizeof(ver_path)) continue;
        if (!vm_is_directory(ver_path)) continue;

        n = snprintf(versions[count], VM_MAX_VERSION, "%s", entry->d_name);
        if (n < 0 || (size_t)n >= VM_MAX_VERSION) continue;
        count++;
    }

    closedir(dir);
    return count;
}


/* ══════════════════════════════════════════════════════════════════
 *  LIBCURL HTTP UTILITIES
 * ══════════════════════════════════════════════════════════════════ */

void vm_curl_response_init(vm_curl_response_t *resp)
{
    resp->data = NULL;
    resp->size = 0;
    resp->cap  = 0;
}

void vm_curl_response_free(vm_curl_response_t *resp)
{
    free(resp->data);
    resp->data = NULL;
    resp->size = 0;
    resp->cap  = 0;
}

/*
 * libcurl write callback: appends received data to a dynamic buffer.
 * Called by libcurl when data is received from the server.
 *
 * NOTE: Named vm_curl_write_cb to avoid collision with the
 * curl_write_callback typedef in newer libcurl headers (>=7.64).
 */
static size_t vm_curl_write_cb(void *contents, size_t size,
                               size_t nmemb, void *userp)
{
    size_t total = size * nmemb;
    vm_curl_response_t *resp = (vm_curl_response_t *)userp;

    /* Grow the buffer if needed (doubling strategy) */
    size_t needed = resp->size + total + 1;
    if (needed > resp->cap) {
        size_t new_cap = resp->cap == 0 ? 4096 : resp->cap;
        while (new_cap < needed) new_cap *= 2;

        char *new_data = realloc(resp->data, new_cap);
        if (!new_data) return 0; /* Signal error to libcurl */

        resp->data = new_data;
        resp->cap  = new_cap;
    }

    memcpy(resp->data + resp->size, contents, total);
    resp->size += total;
    resp->data[resp->size] = '\0';

    return total;
}

/*
 * libcurl write callback for file downloads: writes to a FILE*.
 */
static size_t vm_curl_file_write_cb(void *contents, size_t size,
                                    size_t nmemb, void *userp)
{
    return fwrite(contents, size, nmemb, (FILE *)userp);
}

/*
 * Progress callback for downloads — renders a progress bar.
 * Uses the modern CURLOPT_XFERINFOFUNCTION signature (curl_off_t).
 */
static int vm_curl_progress_cb(void *clientp,
                               curl_off_t dltotal, curl_off_t dlnow,
                               curl_off_t ultotal, curl_off_t ulnow)
{
    (void)clientp;
    (void)ultotal;
    (void)ulnow;

    if (dltotal <= 0) return 0;

    double pct = ((double)dlnow / (double)dltotal) * 100.0;
    int bar_width = 40;
    int filled = (int)(pct * bar_width / 100.0);

    fprintf(stderr, "\r  " VM_COLOR_CYAN "[");
    for (int i = 0; i < bar_width; i++) {
        if (i < filled) fprintf(stderr, "█");
        else            fprintf(stderr, "░");
    }
    fprintf(stderr, "] %.1f%%" VM_COLOR_RESET, pct);

    /* Print download size */
    if (dlnow > 1048576) {
        fprintf(stderr, " (%.1f MB)", (double)dlnow / 1048576.0);
    } else if (dlnow > 1024) {
        fprintf(stderr, " (%.0f KB)", (double)dlnow / 1024.0);
    }

    fflush(stderr);

    if (pct >= 100.0) {
        fprintf(stderr, "\n");
    }

    return 0;
}


vm_error_t vm_curl_download(const char *url, const char *dest_path)
{
    CURL *curl = curl_easy_init();
    if (!curl) {
        VM_ERROR("%s", "curl_easy_init() failed");
        return VM_ERR_NETWORK;
    }

    FILE *fp = fopen(dest_path, "wb");
    if (!fp) {
        VM_ERROR("cannot create %s: %s", dest_path, strerror(errno));
        curl_easy_cleanup(curl);
        return VM_ERR_IO;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, vm_curl_file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 300L);       /* 5 min timeout */
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, vm_curl_progress_cb);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "vercy/" VM_VERSION_STRING);

    /* Enable SSL verification */
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);

    CURLcode res = curl_easy_perform(curl);
    fclose(fp);

    if (res != CURLE_OK) {
        VM_ERROR("download failed: %s", curl_easy_strerror(res));
        unlink(dest_path); /* Remove partial download */
        curl_easy_cleanup(curl);
        return VM_ERR_NETWORK;
    }

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (http_code != 200) {
        VM_ERROR("HTTP %ld for %s", http_code, url);
        unlink(dest_path);
        return VM_ERR_NETWORK;
    }

    return VM_OK;
}


vm_error_t vm_curl_post_json(const char *url, const char *json_body,
                             const char *const *headers,
                             vm_curl_response_t *resp)
{
    CURL *curl = curl_easy_init();
    if (!curl) {
        VM_ERROR("%s", "curl_easy_init() failed");
        return VM_ERR_NETWORK;
    }

    vm_curl_response_init(resp);

    /* Build headers list */
    struct curl_slist *header_list = NULL;
    header_list = curl_slist_append(header_list,
                                    "Content-Type: application/json");
    if (headers) {
        for (int i = 0; headers[i] != NULL; i++) {
            header_list = curl_slist_append(header_list, headers[i]);
        }
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json_body);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, vm_curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, resp);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 300L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "vercy/" VM_VERSION_STRING);

    CURLcode res = curl_easy_perform(curl);

    curl_slist_free_all(header_list);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        VM_ERROR("POST failed: %s", curl_easy_strerror(res));
        vm_curl_response_free(resp);
        return VM_ERR_NETWORK;
    }

    return VM_OK;
}


/* ══════════════════════════════════════════════════════════════════
 *  ARCHIVE EXTRACTION (libarchive)
 * ══════════════════════════════════════════════════════════════════ */

vm_error_t vm_extract_tarball(const char *archive_path,
                              const char *dest_dir)
{
    struct archive *a = archive_read_new();
    struct archive *ext = archive_write_disk_new();
    struct archive_entry *entry;
    int r;

    /* Support tar.gz, tar.xz, tar.bz2 */
    archive_read_support_format_tar(a);
    archive_read_support_filter_gzip(a);
    archive_read_support_filter_xz(a);
    archive_read_support_filter_bzip2(a);

    /* Preserve permissions and ownership */
    archive_write_disk_set_options(ext,
        ARCHIVE_EXTRACT_TIME |
        ARCHIVE_EXTRACT_PERM |
        ARCHIVE_EXTRACT_ACL |
        ARCHIVE_EXTRACT_FFLAGS);
    archive_write_disk_set_standard_lookup(ext);

    r = archive_read_open_filename(a, archive_path, 10240);
    if (r != ARCHIVE_OK) {
        VM_ERROR("cannot open archive %s: %s",
                 archive_path, archive_error_string(a));
        archive_read_free(a);
        archive_write_free(ext);
        return VM_ERR_EXTRACT;
    }

    /* Ensure destination directory exists */
    vm_ensure_dirs(dest_dir);

    while ((r = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
        const char *entry_path = archive_entry_pathname(entry);

        /* Strip the first path component (like tar --strip-components=1)
         * This removes the top-level directory from archives like:
         *   node-v20.11.0-linux-x64/bin/node → bin/node
         */
        const char *slash = strchr(entry_path, '/');
        if (slash == NULL) {
            /* Top-level entry without slash — skip (it's the directory itself) */
            archive_read_data_skip(a);
            continue;
        }
        slash++; /* Skip the '/' */
        if (*slash == '\0') {
            /* Entry was just "dirname/" — skip */
            archive_read_data_skip(a);
            continue;
        }

        /* Construct the output path: dest_dir + stripped entry path */
        char out_path[VM_MAX_PATH];
        snprintf(out_path, sizeof(out_path), "%s/%s", dest_dir, slash);

        /* Update the entry with the new output path */
        archive_entry_set_pathname(entry, out_path);

        /* Write the entry (creates directories/files as needed) */
        r = archive_write_header(ext, entry);
        if (r != ARCHIVE_OK) {
            VM_WARN("extract header: %s", archive_error_string(ext));
        } else if (archive_entry_size(entry) > 0) {
            /* Copy the file data */
            const void *buf;
            size_t size;
            int64_t offset;

            while ((r = archive_read_data_block(a, &buf, &size, &offset))
                   == ARCHIVE_OK) {
                archive_write_data_block(ext, buf, size, offset);
            }

            if (r != ARCHIVE_EOF) {
                VM_WARN("extract data: %s", archive_error_string(a));
            }
        }

        archive_write_finish_entry(ext);
    }

    if (r != ARCHIVE_EOF) {
        VM_ERROR("archive read error: %s", archive_error_string(a));
    }

    archive_read_close(a);
    archive_read_free(a);
    archive_write_close(ext);
    archive_write_free(ext);

    return (r == ARCHIVE_EOF) ? VM_OK : VM_ERR_EXTRACT;
}


/* ══════════════════════════════════════════════════════════════════
 *  DOWNLOAD URL RESOLUTION
 * ══════════════════════════════════════════════════════════════════ */

/*
 * Detect the current platform (OS + architecture).
 * Returns strings suitable for download URL construction.
 */
static void detect_platform(const char **os_out, const char **arch_out)
{
    #if defined(__linux__)
        *os_out = "linux";
    #elif defined(__APPLE__)
        *os_out = "darwin";
    #else
        *os_out = "linux"; /* Default fallback */
    #endif

    #if defined(__x86_64__) || defined(__amd64__)
        *arch_out = "x64";
    #elif defined(__aarch64__) || defined(__arm64__)
        *arch_out = "arm64";
    #else
        *arch_out = "x64"; /* Default fallback */
    #endif
}


vm_error_t vm_get_download_url(const char *tool, const char *version,
                               char *url_out, size_t url_size)
{
    const char *os;
    const char *arch;
    detect_platform(&os, &arch);

    int written = 0;

    if (strcmp(tool, "node") == 0) {
        /* Node.js official prebuilt binaries */
        written = snprintf(url_out, url_size,
            "https://nodejs.org/dist/v%s/node-v%s-%s-%s.tar.gz",
            version, version, os, arch);
    }
    else if (strcmp(tool, "go") == 0) {
        /* Go official prebuilt binaries */
        const char *go_arch = strcmp(arch, "x64") == 0 ? "amd64" : arch;
        written = snprintf(url_out, url_size,
            "https://go.dev/dl/go%s.%s-%s.tar.gz",
            version, os, go_arch);
    }
    else if (strcmp(tool, "python3") == 0) {
        /* Python standalone builds from indygreg/python-build-standalone */
        const char *py_arch = strcmp(arch, "x64") == 0 ? "x86_64" : "aarch64";
        written = snprintf(url_out, url_size,
            "https://github.com/indygreg/python-build-standalone/releases/"
            "download/20240107/cpython-%s+20240107-%s-unknown-%s-gnu-install_only.tar.gz",
            version, py_arch, os);
    }
    else if (strcmp(tool, "rust") == 0) {
        /* Rust standalone installer */
        const char *rust_arch = strcmp(arch, "x64") == 0
            ? "x86_64" : "aarch64";
        const char *rust_os = strcmp(os, "linux") == 0
            ? "unknown-linux-gnu" : "apple-darwin";
        written = snprintf(url_out, url_size,
            "https://static.rust-lang.org/dist/rust-%s-%s-%s.tar.gz",
            version, rust_arch, rust_os);
    }
    else if (strcmp(tool, "gcc") == 0) {
        /* GCC source tarball (prebuilts not universally available) */
        written = snprintf(url_out, url_size,
            "https://ftp.gnu.org/gnu/gcc/gcc-%s/gcc-%s.tar.gz",
            version, version);
    }
    else {
        VM_ERROR("no download URL template for tool: %s", tool);
        return VM_ERR_NOT_FOUND;
    }

    if (written < 0 || (size_t)written >= url_size) {
        return VM_ERR_IO;
    }

    return VM_OK;
}


/* ══════════════════════════════════════════════════════════════════
 *  SHIM SYMLINK MANAGEMENT
 * ══════════════════════════════════════════════════════════════════ */

vm_error_t vm_create_shims(const char *tool)
{
    const vm_tool_meta_t *meta = vm_get_tool_meta(tool);
    if (!meta) {
        VM_ERROR("unknown tool: %s", tool);
        return VM_ERR_NOT_FOUND;
    }

    char base[VM_MAX_PATH];
    char shim_binary[VM_MAX_PATH];
    char shims_dir[VM_MAX_PATH];

    vm_error_t err = vm_get_base_dir(base, sizeof(base));
    if (err != VM_OK) return err;

    int n = snprintf(shim_binary, sizeof(shim_binary), "%s/bin/shim", base);
    if (n < 0 || (size_t)n >= sizeof(shim_binary)) return VM_ERR_IO;

    n = snprintf(shims_dir, sizeof(shims_dir), "%s/shims", base);
    if (n < 0 || (size_t)n >= sizeof(shims_dir)) return VM_ERR_IO;

    /* Ensure shims directory exists */
    vm_ensure_dirs(shims_dir);

    /* Create a symlink for each binary managed by this tool */
    for (int i = 0; meta->binaries[i] != NULL; i++) {
        char link_path[VM_MAX_PATH];
        int len = snprintf(link_path, sizeof(link_path), "%s/%s",
                           shims_dir, meta->binaries[i]);
        if (len < 0 || (size_t)len >= sizeof(link_path)) continue;

        /* Remove existing symlink if present */
        unlink(link_path);

        /* Create the symlink: shims/node → ../bin/shim */
        if (symlink(shim_binary, link_path) != 0) {
            VM_WARN("symlink(%s → %s): %s",
                    link_path, shim_binary, strerror(errno));
            /* Continue with other binaries even if one fails */
        } else {
            VM_DEBUG("created shim: %s → %s",
                     meta->binaries[i], shim_binary);
        }
    }

    return VM_OK;
}
