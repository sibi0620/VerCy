/*
 * cli.c — CLI Command Router & Main Entry Point
 * =================================================
 * This is the main entry point for the `vercy` binary.
 * It routes commands to the appropriate module:
 *
 *   vercy install <tool> <version>  →  Download + extract + shim
 *   vercy set <tool> <version>      →  Write .tool-versions
 *   vercy list                      →  Show installed tools/versions
 *   vercy tui                       →  Launch ncurses dashboard
 *   vercy ai <subcommand>           →  AI assistant
 *   vercy help                      →  Usage help
 *
 * Copyright (c) 2026 vercy contributors
 * SPDX-License-Identifier: MIT
 */

#define _POSIX_C_SOURCE 200809L

#include "vercy.h"
#include "utils.h"
#include "tui.h"
#include "ai.h"

#include <curl/curl.h>

/* ══════════════════════════════════════════════════════════════════
 *  BANNER & HELP
 * ══════════════════════════════════════════════════════════════════ */

static void print_banner(void)
{
       printf("\n");
       printf("  %s╔═══════════════════════════════════════════════╗%s\n",
              VM_COLOR_CYAN, VM_COLOR_RESET);
       printf("  %s║%s   %svercy%s — Polyglot Toolchain Version Mgr  %s    ║%s\n",
              VM_COLOR_CYAN, VM_COLOR_RESET,
              VM_COLOR_BOLD, VM_COLOR_RESET,
              VM_COLOR_CYAN, VM_COLOR_RESET);
       printf("  %s║%s   v%s  •  C99/POSIX  •  Sub-ms switching   %s║%s\n",
              VM_COLOR_CYAN, VM_COLOR_RESET,
              VM_VERSION_STRING,
              VM_COLOR_CYAN, VM_COLOR_RESET);
       printf("  %s╚═══════════════════════════════════════════════╝%s\n",
              VM_COLOR_CYAN, VM_COLOR_RESET);
       printf("\n");
}

static void print_help(void)
{
       print_banner();

       printf("  %sUSAGE%s\n", VM_COLOR_BOLD, VM_COLOR_RESET);
       printf("    vercy <command> [arguments]\n\n");

       printf("  %sCOMMANDS%s\n", VM_COLOR_BOLD, VM_COLOR_RESET);

       printf("    %sinstall%s <tool> <version>   Download and install a tool version\n",
              VM_COLOR_GREEN, VM_COLOR_RESET);
       printf("    %sset%s <tool> <version>       Set tool version for current directory\n",
              VM_COLOR_GREEN, VM_COLOR_RESET);
       printf("    %slist%s                       List installed tools and versions\n",
              VM_COLOR_GREEN, VM_COLOR_RESET);
       printf("    %stui%s                        Launch interactive TUI dashboard\n",
              VM_COLOR_GREEN, VM_COLOR_RESET);
       printf("    %sai%s diagnose                AI-powered build error analysis\n",
              VM_COLOR_GREEN, VM_COLOR_RESET);
       printf("    %sai%s scan                    AI-powered codebase tool detection\n",
              VM_COLOR_GREEN, VM_COLOR_RESET);
       printf("    %shelp%s                       Show this help message\n",
              VM_COLOR_GREEN, VM_COLOR_RESET);
       printf("    %sversion%s                    Show version information\n",
              VM_COLOR_GREEN, VM_COLOR_RESET);

       printf("\n  %sSUPPORTED TOOLS%s\n", VM_COLOR_BOLD, VM_COLOR_RESET);
       for (int i = 0; i < VM_TOOL_COUNT; i++)
       {
              printf("    %s%-10s%s %s",
                     VM_COLOR_CYAN, VM_TOOLS[i].name, VM_COLOR_RESET,
                     VM_TOOLS[i].display);
              printf("  %s(", VM_COLOR_DIM);
              for (int j = 0; VM_TOOLS[i].binaries[j] != NULL; j++)
              {
                     if (j > 0)
                            printf(", ");
                     printf("%s", VM_TOOLS[i].binaries[j]);
              }
              printf(")%s\n", VM_COLOR_RESET);
       }

       printf("\n  %sEXAMPLES%s\n", VM_COLOR_BOLD, VM_COLOR_RESET);
       printf("    %s$%s vercy install node 20.11.0\n",
              VM_COLOR_DIM, VM_COLOR_RESET);
       printf("    %s$%s vercy set python3 3.12.1\n",
              VM_COLOR_DIM, VM_COLOR_RESET);
       printf("    %s$%s vercy tui\n",
              VM_COLOR_DIM, VM_COLOR_RESET);
       printf("    %s$%s make 2>&1 | vercy ai diagnose\n",
              VM_COLOR_DIM, VM_COLOR_RESET);
       printf("    %s$%s cd myproject && vercy ai scan\n",
              VM_COLOR_DIM, VM_COLOR_RESET);

       printf("\n  %sSETUP%s\n", VM_COLOR_BOLD, VM_COLOR_RESET);
       printf("    Add to your shell profile (~/.bashrc or ~/.zshrc):\n");
       printf("    %sexport PATH=\"$HOME/.vercy/shims:$HOME/.vercy/bin:$PATH\"%s\n",
              VM_COLOR_YELLOW, VM_COLOR_RESET);
       printf("\n");
}

/* ══════════════════════════════════════════════════════════════════
 *  INSTALL COMMAND
 * ══════════════════════════════════════════════════════════════════ */

static vm_error_t cmd_install(const char *tool, const char *version)
{
       printf("\n  %s%s Installing %s %s...%s\n\n",
              VM_COLOR_CYAN, VM_SYM_INFO, tool, version, VM_COLOR_RESET);

       /* Validate tool name */
       if (vm_get_tool_meta(tool) == NULL)
       {
              printf("  %s%s Unknown tool: %s%s\n",
                     VM_COLOR_RED, VM_SYM_CROSS, tool, VM_COLOR_RESET);
              printf("  Supported tools: ");
              for (int i = 0; i < VM_TOOL_COUNT; i++)
              {
                     printf("%s%s", VM_TOOLS[i].name,
                            i < VM_TOOL_COUNT - 1 ? ", " : "\n");
              }
              printf("\n");
              return VM_ERR_ARGS;
       }

       /* Check if already installed */
       char base[VM_MAX_PATH];
       char install_dir[VM_MAX_PATH];

       vm_error_t err = vm_get_base_dir(base, sizeof(base));
       if (err != VM_OK)
              return err;

       int n = snprintf(install_dir, sizeof(install_dir), "%s/installs/%s/%s",
                        base, tool, version);
       if (n < 0 || (size_t)n >= sizeof(install_dir))
       {
              return VM_ERR_IO;
       }

       if (vm_is_directory(install_dir))
       {
              printf("  %s%s %s %s is already installed.%s\n",
                     VM_COLOR_YELLOW, VM_SYM_WARN, tool, version, VM_COLOR_RESET);
              printf("  Location: %s%s%s\n\n",
                     VM_COLOR_DIM, install_dir, VM_COLOR_RESET);
              return VM_ERR_EXISTS;
       }

       /* Resolve download URL */
       char url[VM_MAX_URL];
       err = vm_get_download_url(tool, version, url, sizeof(url));
       if (err != VM_OK)
       {
              printf("  %s%s Cannot resolve download URL for %s %s%s\n\n",
                     VM_COLOR_RED, VM_SYM_CROSS, tool, version, VM_COLOR_RESET);
              return err;
       }

       printf("  %sURL:%s %s\n\n", VM_COLOR_DIM, VM_COLOR_RESET, url);

       /* Create install directory */
       err = vm_ensure_dirs(install_dir);
       if (err != VM_OK)
       {
              printf("  %s%s Cannot create directory: %s%s\n\n",
                     VM_COLOR_RED, VM_SYM_CROSS, install_dir, VM_COLOR_RESET);
              return err;
       }

       /* Download */
       char archive_path[VM_MAX_PATH];
       snprintf(archive_path, sizeof(archive_path),
                "/tmp/vercy_%s_%s.tar.gz", tool, version);

       printf("  %s Downloading...%s\n", VM_SYM_ARROW, VM_COLOR_RESET);
       err = vm_curl_download(url, archive_path);
       if (err != VM_OK)
       {
              printf("\n  %s%s Download failed.%s\n\n",
                     VM_COLOR_RED, VM_SYM_CROSS, VM_COLOR_RESET);
              return err;
       }

       /* Extract */
       printf("\n  %s Extracting...%s\n", VM_SYM_ARROW, VM_COLOR_RESET);
       err = vm_extract_tarball(archive_path, install_dir);
       if (err != VM_OK)
       {
              printf("  %s%s Extraction failed.%s\n\n",
                     VM_COLOR_RED, VM_SYM_CROSS, VM_COLOR_RESET);
              /* Clean up on failure */
              unlink(archive_path);
              return err;
       }

       /* Clean up archive */
       unlink(archive_path);

       /* Create shims */
       printf("  %s Creating shims...%s\n", VM_SYM_ARROW, VM_COLOR_RESET);
       err = vm_create_shims(tool);
       if (err != VM_OK)
       {
              printf("  %s%s Shim creation warning (non-fatal).%s\n",
                     VM_COLOR_YELLOW, VM_SYM_WARN, VM_COLOR_RESET);
       }

       printf("\n  %s%s %s %s installed successfully!%s\n",
              VM_COLOR_GREEN, VM_SYM_CHECK, tool, version, VM_COLOR_RESET);
       printf("  %sLocation:%s %s\n",
              VM_COLOR_DIM, VM_COLOR_RESET, install_dir);
       printf("  %sActivate:%s vercy set %s %s\n\n",
              VM_COLOR_DIM, VM_COLOR_RESET, tool, version);

       return VM_OK;
}

/* ══════════════════════════════════════════════════════════════════
 *  SET COMMAND
 * ══════════════════════════════════════════════════════════════════ */

static vm_error_t cmd_set(const char *tool, const char *version)
{
       /* Verify the version is installed */
       char base[VM_MAX_PATH];
       char install_dir[VM_MAX_PATH];

       vm_error_t err = vm_get_base_dir(base, sizeof(base));
       if (err != VM_OK)
              return err;

       /* Allow "system" as a special version */
       if (strcmp(version, "system") != 0)
       {
              int n = snprintf(install_dir, sizeof(install_dir), "%s/installs/%s/%s",
                               base, tool, version);
              if (n < 0 || (size_t)n >= sizeof(install_dir))
              {
                     return VM_ERR_IO;
              }

              if (!vm_is_directory(install_dir))
              {
                     printf("\n  %s%s %s %s is not installed.%s\n"
                            "  Run: vercy install %s %s\n\n",
                            VM_COLOR_RED, VM_SYM_CROSS, tool, version, VM_COLOR_RESET,
                            tool, version);
                     return VM_ERR_NOT_FOUND;
              }
       }

       /* Write to .tool-versions in CWD */
       char cwd[VM_MAX_PATH];
       if (getcwd(cwd, sizeof(cwd)) == NULL)
       {
              printf("\n  %s%s Cannot determine current directory.%s\n\n",
                     VM_COLOR_RED, VM_SYM_CROSS, VM_COLOR_RESET);
              return VM_ERR_IO;
       }

       char tv_path[VM_MAX_PATH];
       int n = snprintf(tv_path, sizeof(tv_path), "%s/%s", cwd, VM_TOOL_VERSIONS);
       if (n < 0 || (size_t)n >= sizeof(tv_path))
       {
              return VM_ERR_IO;
       }

       err = vm_write_tool_versions(tv_path, tool, version);
       if (err != VM_OK)
       {
              printf("\n  %s%s Failed to write .tool-versions%s\n\n",
                     VM_COLOR_RED, VM_SYM_CROSS, VM_COLOR_RESET);
              return err;
       }

       printf("\n  %s%s Set %s%s%s %s %s%s%s in %s\n\n",
              VM_COLOR_GREEN, VM_SYM_CHECK,
              VM_COLOR_BOLD, tool, VM_COLOR_RESET,
              VM_SYM_ARROW,
              VM_COLOR_CYAN, version, VM_COLOR_RESET,
              tv_path);

       return VM_OK;
}

/* ══════════════════════════════════════════════════════════════════
 *  LIST COMMAND
 * ══════════════════════════════════════════════════════════════════ */

static vm_error_t cmd_list(void)
{
       print_banner();

       /* Find and parse .tool-versions */
       char tv_path[VM_MAX_PATH];
       vm_tool_versions_t active;
       memset(&active, 0, sizeof(active));

       bool has_active = (vm_find_tool_versions(NULL, tv_path,
                                                sizeof(tv_path)) == VM_OK);
       if (has_active)
       {
              vm_read_tool_versions(tv_path, &active);
              printf("  %sActive config:%s %s\n\n",
                     VM_COLOR_DIM, VM_COLOR_RESET, tv_path);
       }

       /* List installed tools */
       char tools[VM_MAX_TOOLS][VM_MAX_TOOL_NAME];
       int tool_count = vm_list_installed_tools(tools, VM_MAX_TOOLS);

       if (tool_count <= 0)
       {
              printf("  %s%s No tools installed yet.%s\n",
                     VM_COLOR_YELLOW, VM_SYM_WARN, VM_COLOR_RESET);
              printf("  Run: vercy install <tool> <version>\n\n");
              return VM_OK;
       }

       for (int i = 0; i < tool_count; i++)
       {
              const vm_tool_meta_t *meta = vm_get_tool_meta(tools[i]);
              const char *display = meta ? meta->display : tools[i];
              const char *active_ver = vm_lookup_version(&active, tools[i]);

              printf("  %s%s%s %s(%s)%s\n",
                     VM_COLOR_BOLD, display, VM_COLOR_RESET,
                     VM_COLOR_DIM, tools[i], VM_COLOR_RESET);

              /* List versions */
              char versions[VM_MAX_VERSIONS][VM_MAX_VERSION];
              int ver_count = vm_list_installed_versions(
                  tools[i], versions, VM_MAX_VERSIONS);

              if (ver_count <= 0)
              {
                     printf("    %s(no versions installed)%s\n",
                            VM_COLOR_DIM, VM_COLOR_RESET);
              }
              else
              {
                     for (int j = 0; j < ver_count; j++)
                     {
                            bool is_active = (active_ver &&
                                              strcmp(versions[j], active_ver) == 0);

                            if (is_active)
                            {
                                   printf("    %s%s %s  [active]%s\n",
                                          VM_COLOR_GREEN, VM_SYM_STAR,
                                          versions[j], VM_COLOR_RESET);
                            }
                            else
                            {
                                   printf("    %s  %s%s\n",
                                          VM_COLOR_DIM, versions[j], VM_COLOR_RESET);
                            }
                     }
              }
              printf("\n");
       }

       return VM_OK;
}

/* ══════════════════════════════════════════════════════════════════
 *  MAIN
 * ══════════════════════════════════════════════════════════════════ */

int main(int argc, char *argv[])
{
       /* Initialize libcurl globally (must be called before any threads) */
       curl_global_init(CURL_GLOBAL_DEFAULT);

       /* Ensure the base directory structure exists */
       vm_ensure_base_dirs();

       /* No arguments → show help */
       if (argc < 2)
       {
              print_help();
              curl_global_cleanup();
              return 0;
       }

       const char *command = argv[1];
       vm_error_t result = VM_OK;

       /* ── Command Routing ──────────────────────────────────────── */

       if (strcmp(command, "install") == 0)
       {
              if (argc < 4)
              {
                     printf("\n  %s%s Usage: vercy install <tool> <version>%s\n",
                            VM_COLOR_RED, VM_SYM_CROSS, VM_COLOR_RESET);
                     printf("  Example: vercy install node 20.11.0\n\n");
                     result = VM_ERR_ARGS;
              }
              else
              {
                     result = cmd_install(argv[2], argv[3]);
              }
       }
       else if (strcmp(command, "set") == 0)
       {
              if (argc < 4)
              {
                     printf("\n  %s%s Usage: vercy set <tool> <version>%s\n",
                            VM_COLOR_RED, VM_SYM_CROSS, VM_COLOR_RESET);
                     printf("  Example: vercy set node 20.11.0\n\n");
                     result = VM_ERR_ARGS;
              }
              else
              {
                     result = cmd_set(argv[2], argv[3]);
              }
       }
       else if (strcmp(command, "list") == 0)
       {
              result = cmd_list();
       }
       else if (strcmp(command, "tui") == 0)
       {
              result = vm_tui_main();
       }
       else if (strcmp(command, "ai") == 0)
       {
              result = vm_ai_main(argc, argv);
       }
       else if (strcmp(command, "help") == 0 ||
                strcmp(command, "--help") == 0 ||
                strcmp(command, "-h") == 0)
       {
              print_help();
       }
       else if (strcmp(command, "version") == 0 ||
                strcmp(command, "--version") == 0 ||
                strcmp(command, "-v") == 0)
       {
              printf("vercy %s\n", VM_VERSION_STRING);
       }
       else
       {
              printf("\n  %s%s Unknown command: %s%s\n",
                     VM_COLOR_RED, VM_SYM_CROSS, command, VM_COLOR_RESET);
              printf("  Run '%svercy help%s' for usage.\n\n",
                     VM_COLOR_CYAN, VM_COLOR_RESET);
              result = VM_ERR_ARGS;
       }

       curl_global_cleanup();
       return (result == VM_OK) ? 0 : 1;
}
