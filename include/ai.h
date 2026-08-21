/*
 * ai.h — AI Assistant Module Prototypes
 * =======================================
 * OpenAI / Ollama integration for build diagnostics and
 * codebase toolchain version inference.
 */

#ifndef AI_H
#define AI_H

#include "vercy.h"

/* ──────────────────── Configuration ──────────────────────────── */

/*
 * Load AI configuration from environment variables and config file.
 * Priority: env vars > config.json > defaults
 *
 * Environment variables:
 *   VERCY_AI_KEY      — API key for OpenAI
 *   VERCY_AI_MODEL    — Model name (default: gpt-4o-mini / llama3)
 *   VERCY_AI_ENDPOINT — Custom API endpoint URL
 *   VERCY_AI_BACKEND  — "openai" or "ollama"
 */
vm_error_t vm_ai_load_config(vm_ai_config_t *config);

/* ──────────────────── Diagnose Mode ─────────────────────────── */

/*
 * Read build error output from stdin (piped) or a file,
 * send to AI for analysis, and display actionable suggestions.
 *
 * The AI identifies:
 *   - Missing library versions (GLIBCXX, libc, etc.)
 *   - Runtime/compiler version mismatches
 *   - node-gyp / native module build failures
 *   - Python version incompatibilities
 *
 * Returns VM_OK on success, or an error code.
 */
vm_error_t vm_ai_diagnose(const vm_ai_config_t *config);

/* ──────────────────── Scan Mode ─────────────────────────────── */

/*
 * Scan the current directory for project indicator files
 * and infer the required toolchain versions.
 *
 * Files scanned:
 *   package.json     → node version (engines.node)
 *   .nvmrc           → node version
 *   .node-version    → node version
 *   requirements.txt → python version
 *   pyproject.toml   → python version (python_requires)
 *   go.mod           → go version
 *   Cargo.toml       → rust version (rust-version / edition)
 *   CMakeLists.txt   → gcc version hints
 *
 * Generates a .tool-versions file with inferred versions.
 * Returns VM_OK on success.
 */
vm_error_t vm_ai_scan(const vm_ai_config_t *config);

/* ──────────────────── AI Entry Point ────────────────────────── */

/*
 * Main entry point for `vercy ai <subcommand>`.
 * Dispatches to diagnose or scan based on argv.
 */
vm_error_t vm_ai_main(int argc, char *argv[]);

/* ──────────────────── Internal Helpers ───────────────────────── */

/*
 * Send a chat completion request to the configured AI backend.
 * `system_prompt` sets the AI persona/instructions.
 * `user_message` is the user's input/context.
 * `response_out` receives the AI's text response (heap-allocated).
 * Caller must free() response_out.
 */
vm_error_t vm_ai_chat(const vm_ai_config_t *config,
                      const char *system_prompt,
                      const char *user_message,
                      char **response_out);

#endif /* AI_H */
