/*
 * ai.c — AI Assistant Module
 * ============================
 * Integrates with OpenAI and Ollama APIs to provide:
 *   - Build error diagnosis (version mismatch detection)
 *   - Codebase toolchain scanning (auto-generate .tool-versions)
 *
 * Uses libcurl for HTTP and cJSON for JSON parsing.
 *
 * Copyright (c) 2026 vercy contributors
 * SPDX-License-Identifier: MIT
 */

#define _POSIX_C_SOURCE 200809L

#include "vercy.h"
#include "ai.h"
#include "utils.h"

#include <cjson/cJSON.h>
#include <curl/curl.h>


/* ══════════════════════════════════════════════════════════════════
 *  AI SYSTEM PROMPTS
 * ══════════════════════════════════════════════════════════════════ */

static const char *AI_DIAGNOSE_SYSTEM_PROMPT =
    "You are a build error diagnostics expert integrated into vercy, "
    "a polyglot toolchain version manager. Your job is to analyze build "
    "errors, compiler outputs, and runtime error logs to identify:\n\n"
    "1. Missing or incompatible library versions (GLIBCXX, libc, etc.)\n"
    "2. Runtime/compiler version mismatches\n"
    "3. node-gyp / native module build failures\n"
    "4. Python version incompatibilities\n"
    "5. Missing system dependencies\n\n"
    "For each issue found, respond in this EXACT format:\n"
    "ISSUE: <brief description>\n"
    "TOOL: <tool name (node/python3/go/rust/gcc)>\n"
    "VERSION: <recommended version to install>\n"
    "COMMAND: vercy install <tool> <version>\n"
    "EXPLANATION: <brief explanation of why this fixes the issue>\n\n"
    "If you cannot determine a specific version, suggest the latest LTS/stable. "
    "Be concise and actionable. Do NOT include any markdown formatting.";

static const char *AI_SCAN_SYSTEM_PROMPT =
    "You are a toolchain version inference engine for vercy. "
    "Given the contents of project configuration files, determine the "
    "required tool versions.\n\n"
    "Analyze these files to infer versions:\n"
    "- package.json: look at engines.node, engines.npm fields\n"
    "- .nvmrc / .node-version: direct version specification\n"
    "- requirements.txt: look for python_requires or version comments\n"
    "- pyproject.toml: look at [project] requires-python\n"
    "- go.mod: look at the 'go X.Y' directive\n"
    "- Cargo.toml: look at rust-version or edition field\n"
    "- CMakeLists.txt: look at CMAKE_C_STANDARD, target_compile_features\n\n"
    "Respond ONLY with lines in this format (one per tool):\n"
    "<tool> <version>\n\n"
    "Example response:\n"
    "node 20.11.0\n"
    "python3 3.12.1\n"
    "go 1.22.0\n\n"
    "Only include tools that are clearly needed by the project. "
    "Do NOT include explanations or any other text.";


/* ══════════════════════════════════════════════════════════════════
 *  CONFIGURATION
 * ══════════════════════════════════════════════════════════════════ */

vm_error_t vm_ai_load_config(vm_ai_config_t *config)
{
    memset(config, 0, sizeof(*config));

    /* Default to Ollama (runs locally, no API key needed) */
    config->use_ollama = true;
    snprintf(config->model, sizeof(config->model), "llama3");
    snprintf(config->endpoint, sizeof(config->endpoint),
             "http://localhost:11434/api/generate");

    /* 1. Try loading from config.json first */
    char base[VM_MAX_PATH];
    if (vm_get_base_dir(base, sizeof(base)) == VM_OK) {
        char config_path[VM_MAX_PATH];
        int n = snprintf(config_path, sizeof(config_path),
                         "%s/config.json", base);
        if (n >= 0 && (size_t)n < sizeof(config_path)) {
            if (vm_file_exists(config_path)) {
                char *json_str = vm_read_file(config_path);
                if (json_str) {
                    cJSON *json = cJSON_Parse(json_str);
                    if (json) {
                        cJSON *ai = cJSON_GetObjectItem(json, "ai");
                        if (ai) {
                            cJSON *jkey = cJSON_GetObjectItem(ai, "api_key");
                            if (jkey && cJSON_IsString(jkey)) {
                                snprintf(config->api_key,
                                         sizeof(config->api_key),
                                         "%s", jkey->valuestring);
                            }
                            cJSON *jmodel = cJSON_GetObjectItem(ai, "model");
                            if (jmodel && cJSON_IsString(jmodel)) {
                                snprintf(config->model,
                                         sizeof(config->model),
                                         "%s", jmodel->valuestring);
                            }
                            cJSON *jendpoint = cJSON_GetObjectItem(ai, "endpoint");
                            if (jendpoint && cJSON_IsString(jendpoint)) {
                                snprintf(config->endpoint,
                                         sizeof(config->endpoint),
                                         "%s", jendpoint->valuestring);
                            }
                            cJSON *jbackend = cJSON_GetObjectItem(ai, "backend");
                            if (jbackend && cJSON_IsString(jbackend)) {
                                config->use_ollama =
                                    (strcmp(jbackend->valuestring, "ollama") == 0);
                            }
                        }
                        cJSON_Delete(json);
                    }
                    free(json_str);
                }
            }
        }
    }

    /* 2. Check environment variables (highest priority) */
    const char *backend = getenv("VERCY_AI_BACKEND");
    if (backend) {
        if (strcmp(backend, "openai") == 0) {
            config->use_ollama = false;
        } else if (strcmp(backend, "ollama") == 0) {
            config->use_ollama = true;
        }
    }

    const char *key = getenv("VERCY_AI_KEY");
    if (key) {
        snprintf(config->api_key, sizeof(config->api_key), "%s", key);
        /* If a key is provided and backend is unset, default to OpenAI */
        if (!backend) {
            config->use_ollama = false;
        }
    }

    const char *model = getenv("VERCY_AI_MODEL");
    if (model) {
        snprintf(config->model, sizeof(config->model), "%s", model);
    }

    const char *endpoint = getenv("VERCY_AI_ENDPOINT");
    if (endpoint) {
        snprintf(config->endpoint, sizeof(config->endpoint), "%s", endpoint);
    }

    /* If switching to OpenAI and they didn't override the model/endpoint in config.json/env vars,
       we should ensure they have the proper OpenAI defaults. */
    if (!config->use_ollama) {
        if (strcmp(config->model, "llama3") == 0) {
            snprintf(config->model, sizeof(config->model), "gpt-4o-mini");
        }
        if (strcmp(config->endpoint, "http://localhost:11434/api/generate") == 0) {
            snprintf(config->endpoint, sizeof(config->endpoint),
                     "https://api.openai.com/v1/chat/completions");
        }
    }

    /* Validate: OpenAI requires an API key */
    if (!config->use_ollama && config->api_key[0] == '\0') {
        VM_WARN("%s", "OpenAI backend selected but no API key found.");
        VM_WARN("%s", "Set VERCY_AI_KEY or add to ~/.vercy/config.json");
        VM_WARN("%s", "Falling back to Ollama (local).");
        config->use_ollama = true;
        snprintf(config->model, sizeof(config->model), "llama3");
        snprintf(config->endpoint, sizeof(config->endpoint),
                 "http://localhost:11434/api/generate");
    }

    return VM_OK;
}


/* ══════════════════════════════════════════════════════════════════
 *  AI CHAT API
 * ══════════════════════════════════════════════════════════════════ */

/*
 * Build JSON request body for OpenAI Chat Completions API.
 * Returns a heap-allocated JSON string. Caller must free().
 */
static char *build_openai_request(const char *model,
                                  const char *system_prompt,
                                  const char *user_message)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "model", model);
    cJSON_AddNumberToObject(root, "temperature", 0.3);
    cJSON_AddNumberToObject(root, "max_tokens", 2048);

    cJSON *messages = cJSON_CreateArray();

    /* System message */
    cJSON *sys_msg = cJSON_CreateObject();
    cJSON_AddStringToObject(sys_msg, "role", "system");
    cJSON_AddStringToObject(sys_msg, "content", system_prompt);
    cJSON_AddItemToArray(messages, sys_msg);

    /* User message */
    cJSON *usr_msg = cJSON_CreateObject();
    cJSON_AddStringToObject(usr_msg, "role", "user");
    cJSON_AddStringToObject(usr_msg, "content", user_message);
    cJSON_AddItemToArray(messages, usr_msg);

    cJSON_AddItemToObject(root, "messages", messages);

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json_str;
}

/*
 * Build JSON request body for Ollama Generate API.
 * Returns a heap-allocated JSON string. Caller must free().
 */
static char *build_ollama_request(const char *model,
                                  const char *system_prompt,
                                  const char *user_message)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "model", model);
    cJSON_AddBoolToObject(root, "stream", 0);

    /* Ollama uses a combined prompt with system instruction */
    size_t prompt_len = strlen(system_prompt) + strlen(user_message) + 64;
    char *combined = malloc(prompt_len);
    if (!combined) {
        cJSON_Delete(root);
        return NULL;
    }
    snprintf(combined, prompt_len,
             "System: %s\n\nUser Input:\n%s",
             system_prompt, user_message);

    cJSON_AddStringToObject(root, "prompt", combined);
    free(combined);

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json_str;
}

/*
 * Parse the AI response from the JSON body.
 * Returns a heap-allocated string with the text response.
 * Caller must free().
 */
static char *parse_openai_response(const char *json_str)
{
    cJSON *root = cJSON_Parse(json_str);
    if (!root) return NULL;

    /* Navigate: choices[0].message.content */
    cJSON *choices = cJSON_GetObjectItem(root, "choices");
    if (!choices || !cJSON_IsArray(choices) ||
        cJSON_GetArraySize(choices) == 0) {
        /* Check for error message */
        cJSON *error = cJSON_GetObjectItem(root, "error");
        if (error) {
            cJSON *msg = cJSON_GetObjectItem(error, "message");
            if (msg && cJSON_IsString(msg)) {
                char *err_str = strdup(msg->valuestring);
                cJSON_Delete(root);
                return err_str;
            }
        }
        cJSON_Delete(root);
        return NULL;
    }

    cJSON *first = cJSON_GetArrayItem(choices, 0);
    cJSON *message = cJSON_GetObjectItem(first, "message");
    cJSON *content = cJSON_GetObjectItem(message, "content");

    char *result = NULL;
    if (content && cJSON_IsString(content)) {
        result = strdup(content->valuestring);
    }

    cJSON_Delete(root);
    return result;
}

static char *parse_ollama_response(const char *json_str)
{
    cJSON *root = cJSON_Parse(json_str);
    if (!root) return NULL;

    cJSON *response = cJSON_GetObjectItem(root, "response");

    char *result = NULL;
    if (response && cJSON_IsString(response)) {
        result = strdup(response->valuestring);
    }

    cJSON_Delete(root);
    return result;
}


vm_error_t vm_ai_chat(const vm_ai_config_t *config,
                      const char *system_prompt,
                      const char *user_message,
                      char **response_out)
{
    *response_out = NULL;

    /* Build the request JSON */
    char *request_body;
    if (config->use_ollama) {
        request_body = build_ollama_request(
            config->model, system_prompt, user_message);
    } else {
        request_body = build_openai_request(
            config->model, system_prompt, user_message);
    }

    if (!request_body) {
        VM_ERROR("%s", "failed to build AI request JSON");
        return VM_ERR_MEMORY;
    }

    /* Build headers */
    char auth_header[512];
    const char *headers[3] = { NULL, NULL, NULL };
    int h = 0;

    if (!config->use_ollama && config->api_key[0] != '\0') {
        snprintf(auth_header, sizeof(auth_header),
                 "Authorization: Bearer %s", config->api_key);
        headers[h++] = auth_header;
    }

    /* Send the request */
    vm_curl_response_t resp;
    vm_error_t err = vm_curl_post_json(
        config->endpoint, request_body, headers, &resp);

    free(request_body);

    if (err != VM_OK) {
        return err;
    }

    /* Parse the response */
    if (config->use_ollama) {
        *response_out = parse_ollama_response(resp.data);
    } else {
        *response_out = parse_openai_response(resp.data);
    }

    vm_curl_response_free(&resp);

    if (!*response_out) {
        VM_ERROR("%s", "failed to parse AI response");
        return VM_ERR_AI;
    }

    return VM_OK;
}


/* ══════════════════════════════════════════════════════════════════
 *  DIAGNOSE COMMAND
 * ══════════════════════════════════════════════════════════════════ */

/*
 * Read build error output from stdin (piped).
 * Returns a heap-allocated string. Caller must free().
 */
static char *read_stdin_input(void)
{
    size_t cap = 4096;
    size_t size = 0;
    char *buf = malloc(cap);
    if (!buf) return NULL;

    char line[VM_MAX_LINE];
    while (fgets(line, sizeof(line), stdin) != NULL) {
        size_t line_len = strlen(line);
        if (size + line_len + 1 > cap) {
            cap *= 2;
            if (cap > (size_t)VM_MAX_RESPONSE) {
                /* Truncate very large inputs */
                break;
            }
            char *new_buf = realloc(buf, cap);
            if (!new_buf) {
                free(buf);
                return NULL;
            }
            buf = new_buf;
        }
        memcpy(buf + size, line, line_len);
        size += line_len;
    }

    buf[size] = '\0';
    return buf;
}


vm_error_t vm_ai_diagnose(const vm_ai_config_t *config)
{
    printf("\n  %s%s Analyzing build output...%s\n\n",
           VM_COLOR_CYAN, VM_SYM_INFO, VM_COLOR_RESET);

    /* Read build errors from stdin */
    char *input = read_stdin_input();
    if (!input || strlen(input) == 0) {
        printf("  %s%s No input received.%s\n"
               "  Usage: make 2>&1 | vercy ai diagnose\n\n",
               VM_COLOR_YELLOW, VM_SYM_WARN, VM_COLOR_RESET);
        free(input);
        return VM_ERR_ARGS;
    }

    /* Truncate to a reasonable size for the AI */
    if (strlen(input) > 8000) {
        input[8000] = '\0';
    }

    /* Query the AI */
    printf("  Sending to %s (%s)...\n",
           config->use_ollama ? "Ollama" : "OpenAI", config->model);

    char *response = NULL;
    vm_error_t err = vm_ai_chat(config, AI_DIAGNOSE_SYSTEM_PROMPT,
                                input, &response);
    free(input);

    if (err != VM_OK) {
        printf("\n  %s%s Failed to get AI response.%s\n",
               VM_COLOR_RED, VM_SYM_CROSS, VM_COLOR_RESET);
        if (config->use_ollama) {
            printf("  Is Ollama running? Start with: ollama serve\n");
        }
        return err;
    }

    /* Display the analysis */
    printf("\n  %s%s═══ Build Diagnosis ═══%s\n\n",
           VM_COLOR_GREEN, VM_SYM_CHECK, VM_COLOR_RESET);

    /* Parse and display results with coloring */
    char *line = strtok(response, "\n");
    while (line) {
        if (strncmp(line, "ISSUE:", 6) == 0) {
            printf("  %s%s %s%s\n",
                   VM_COLOR_YELLOW, VM_SYM_WARN, line, VM_COLOR_RESET);
        } else if (strncmp(line, "COMMAND:", 8) == 0) {
            printf("  %s%s %s%s\n",
                   VM_COLOR_CYAN, VM_SYM_ARROW, line, VM_COLOR_RESET);
        } else if (strncmp(line, "TOOL:", 5) == 0 ||
                   strncmp(line, "VERSION:", 8) == 0) {
            printf("  %s%s  %s%s\n",
                   VM_COLOR_GREEN, VM_SYM_BULLET, line, VM_COLOR_RESET);
        } else if (strncmp(line, "EXPLANATION:", 12) == 0) {
            printf("  %s%s%s\n", VM_COLOR_DIM, line, VM_COLOR_RESET);
        } else {
            printf("  %s\n", line);
        }
        line = strtok(NULL, "\n");
    }

    printf("\n");

    /* Ask user if they want to auto-install */
    /* Parse COMMAND lines from response to extract install commands */
    /* (simplified — in a full implementation, we'd parse structured output) */

    free(response);
    return VM_OK;
}


/* ══════════════════════════════════════════════════════════════════
 *  SCAN COMMAND
 * ══════════════════════════════════════════════════════════════════ */

/*
 * Collect contents of project indicator files in CWD.
 * Returns a combined string of all file contents.
 */
static char *collect_project_files(void)
{
    const char *files[] = {
        "package.json",
        ".nvmrc",
        ".node-version",
        "requirements.txt",
        "pyproject.toml",
        "go.mod",
        "Cargo.toml",
        "CMakeLists.txt",
        "Makefile",
        NULL
    };

    size_t cap = 8192;
    size_t size = 0;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    buf[0] = '\0';

    int found_any = 0;

    for (int i = 0; files[i] != NULL; i++) {
        if (!vm_file_exists(files[i])) continue;

        char *content = vm_read_file(files[i]);
        if (!content) continue;

        found_any = 1;

        /* Add header and content */
        size_t needed = size + strlen(files[i]) + strlen(content) + 64;
        if (needed > cap) {
            cap = needed * 2;
            char *new_buf = realloc(buf, cap);
            if (!new_buf) {
                free(content);
                free(buf);
                return NULL;
            }
            buf = new_buf;
        }

        size += (size_t)snprintf(buf + size, cap - size,
                                 "\n=== %s ===\n%s\n", files[i], content);
        free(content);
    }

    if (!found_any) {
        free(buf);
        return NULL;
    }

    return buf;
}


vm_error_t vm_ai_scan(const vm_ai_config_t *config)
{
    printf("\n  %s%s Scanning project files...%s\n\n",
           VM_COLOR_CYAN, VM_SYM_INFO, VM_COLOR_RESET);

    char *project_data = collect_project_files();
    if (!project_data) {
        printf("  %s%s No project indicator files found in current "
               "directory.%s\n",
               VM_COLOR_YELLOW, VM_SYM_WARN, VM_COLOR_RESET);
        printf("  Supported files: package.json, .nvmrc, go.mod, "
               "Cargo.toml, requirements.txt, pyproject.toml, "
               "CMakeLists.txt, Makefile\n\n");
        return VM_ERR_NOT_FOUND;
    }

    printf("  Analyzing with %s (%s)...\n",
           config->use_ollama ? "Ollama" : "OpenAI", config->model);

    char *response = NULL;
    vm_error_t err = vm_ai_chat(config, AI_SCAN_SYSTEM_PROMPT,
                                project_data, &response);
    free(project_data);

    if (err != VM_OK) {
        printf("\n  %s%s Failed to get AI response.%s\n",
               VM_COLOR_RED, VM_SYM_CROSS, VM_COLOR_RESET);
        return err;
    }

    printf("\n  %s%s Inferred toolchain versions:%s\n\n",
           VM_COLOR_GREEN, VM_SYM_CHECK, VM_COLOR_RESET);

    /* Display the inferred versions */
    char *line_save = NULL;
    char *resp_copy = strdup(response);
    char *line = strtok_r(resp_copy, "\n", &line_save);
    int version_count = 0;

    while (line) {
        vm_trim(line);
        if (strlen(line) > 0 && line[0] != '#') {
            char tool[VM_MAX_TOOL_NAME];
            char ver[VM_MAX_VERSION];
            if (sscanf(line, "%63s %63s", tool, ver) == 2) {
                printf("    %s%s%s %s %s%s%s\n",
                       VM_COLOR_CYAN, tool, VM_COLOR_RESET,
                       VM_SYM_ARROW,
                       VM_COLOR_GREEN, ver, VM_COLOR_RESET);
                version_count++;
            }
        }
        line = strtok_r(NULL, "\n", &line_save);
    }
    free(resp_copy);

    if (version_count == 0) {
        printf("  %s%s Could not infer any tool versions.%s\n",
               VM_COLOR_YELLOW, VM_SYM_WARN, VM_COLOR_RESET);
        free(response);
        return VM_ERR_PARSE;
    }

    /* Ask user to write .tool-versions */
    printf("\n  Write to .tool-versions? [Y/n] ");
    fflush(stdout);

    int ch = getchar();
    if (ch == 'n' || ch == 'N') {
        printf("  Skipped.\n\n");
        free(response);
        return VM_OK;
    }

    /* Write the .tool-versions file */
    char cwd[VM_MAX_PATH];
    if (getcwd(cwd, sizeof(cwd)) == NULL) {
        free(response);
        return VM_ERR_IO;
    }

    char tv_path[VM_MAX_PATH];
    int n = snprintf(tv_path, sizeof(tv_path), "%s/%s", cwd, VM_TOOL_VERSIONS);
    if (n < 0 || (size_t)n >= sizeof(tv_path)) {
        return VM_ERR_IO;
    }

    /* Parse response again and write each entry */
    char *resp_copy2 = strdup(response);
    line = strtok_r(resp_copy2, "\n", &line_save);
    while (line) {
        vm_trim(line);
        char tool[VM_MAX_TOOL_NAME];
        char ver[VM_MAX_VERSION];
        if (sscanf(line, "%63s %63s", tool, ver) == 2) {
            vm_write_tool_versions(tv_path, tool, ver);
        }
        line = strtok_r(NULL, "\n", &line_save);
    }
    free(resp_copy2);
    free(response);

    printf("\n  %s%s Written to %s%s\n\n",
           VM_COLOR_GREEN, VM_SYM_CHECK, tv_path, VM_COLOR_RESET);

    return VM_OK;
}


/* ══════════════════════════════════════════════════════════════════
 *  MAIN ENTRY POINT
 * ══════════════════════════════════════════════════════════════════ */

vm_error_t vm_ai_main(int argc, char *argv[])
{
    if (argc < 3) {
        printf("\n  %sUsage:%s vercy ai <subcommand>\n\n"
               "  %sSubcommands:%s\n"
               "    diagnose   Analyze build errors from piped input\n"
               "               Usage: make 2>&1 | vercy ai diagnose\n\n"
               "    scan       Scan project files and infer tool versions\n"
               "               Usage: cd /path/to/project && vercy ai scan\n\n"
               "  %sConfiguration:%s\n"
               "    VERCY_AI_BACKEND  = openai | ollama (default: ollama)\n"
               "    VERCY_AI_KEY      = your OpenAI API key\n"
               "    VERCY_AI_MODEL    = model name (default: llama3 / gpt-4o-mini)\n"
               "    VERCY_AI_ENDPOINT = custom API endpoint URL\n\n",
               VM_COLOR_BOLD, VM_COLOR_RESET,
               VM_COLOR_BOLD, VM_COLOR_RESET,
               VM_COLOR_BOLD, VM_COLOR_RESET);
        return VM_ERR_ARGS;
    }

    /* Load AI configuration */
    vm_ai_config_t config;
    vm_error_t err = vm_ai_load_config(&config);
    if (err != VM_OK) return err;

    printf("  %sAI Backend:%s %s  %sModel:%s %s\n",
           VM_COLOR_DIM, VM_COLOR_RESET,
           config.use_ollama ? "Ollama (local)" : "OpenAI",
           VM_COLOR_DIM, VM_COLOR_RESET,
           config.model);

    /* Dispatch subcommand */
    const char *subcmd = argv[2];

    if (strcmp(subcmd, "diagnose") == 0) {
        return vm_ai_diagnose(&config);
    }
    else if (strcmp(subcmd, "scan") == 0) {
        return vm_ai_scan(&config);
    }
    else {
        printf("  %s%s Unknown AI subcommand: %s%s\n"
               "  Run 'vercy ai' for usage.\n\n",
               VM_COLOR_RED, VM_SYM_CROSS, subcmd, VM_COLOR_RESET);
        return VM_ERR_ARGS;
    }
}
