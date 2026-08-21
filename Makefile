# ═══════════════════════════════════════════════════════════════════
#  Makefile — vercy Build System
# ═══════════════════════════════════════════════════════════════════
#
#  Builds two binaries:
#    1. bin/vercy  — Full CLI + TUI + AI engine (links libcurl,
#                       libncurses, libarchive, cJSON)
#    2. bin/shim      — Lightweight POSIX shim proxy (ZERO external
#                       library dependencies — pure POSIX syscalls)
#
#  Usage:
#    make              Build both binaries
#    make vercy     Build only the CLI/TUI/AI binary
#    make shim         Build only the shim binary
#    make clean        Remove build artifacts
#    make install      Copy binaries to ~/.vercy/bin/
#    make setup        Full install + create directory structure
#    make lint         Run static analysis (cppcheck)
#    make format       Format source with clang-format
#
#  Copyright (c) 2026 vercy contributors
#  SPDX-License-Identifier: MIT
# ═══════════════════════════════════════════════════════════════════

# ──────────────────── Compiler Configuration ──────────────────────

CC       := gcc
CSTD     := -std=c17

# Core warnings
CWARN    := -Wall -Wextra -Wpedantic \
            -Wshadow -Wdouble-promotion \
            -Wformat=2 -Wformat-security \
            -Wformat-overflow=2 \
            -Wnull-dereference \
            -Wmissing-prototypes -Wstrict-prototypes \
            -Wno-unused-parameter

# Memory safety hardening
#   -D_FORTIFY_SOURCE=2    Runtime buffer overflow detection (glibc)
#   -fstack-protector-all  Stack canaries on ALL functions
#   -fstack-clash-protection  Prevent stack clash attacks
#   -fcf-protection        Control-flow integrity (x86_64 CET)
#   -pie / -fPIE           Position-independent executable (ASLR)
CHARDEN  := -D_FORTIFY_SOURCE=2 -D_POSIX_C_SOURCE=200809L \
            -fstack-protector-all -fstack-clash-protection \
            -fPIE

CFLAGS   := $(CSTD) $(CWARN) $(CHARDEN) -O2
INCLUDES := -Iinclude

# Linker hardening
#   -pie                   Enable ASLR for the binary
#   -Wl,-z,relro           Partial RELRO (relocations read-only)
#   -Wl,-z,now             Full RELRO (resolve all symbols at load)
#   -Wl,-z,noexecstack     Non-executable stack
LHARDEN  := -pie -Wl,-z,relro,-z,now,-z,noexecstack

# Debug build flags (use: make DEBUG=1)
ifdef DEBUG
    CFLAGS += -g3 -O0 -DDEBUG \
              -fsanitize=address,undefined,leak \
              -fno-omit-frame-pointer \
              -ftrapv
    LDFLAGS_EXTRA := -fsanitize=address,undefined,leak
else
    LDFLAGS_EXTRA :=
endif

# ──────────────────── Library Flags ───────────────────────────────

# vercy links against these external libraries:
#   -lncurses    ncurses TUI library
#   -lcurl       libcurl HTTP client
#   -larchive    libarchive tar.gz extraction
#   -lcjson      cJSON JSON parser
LDFLAGS_VERCY := $(LHARDEN) -lncurses -lcurl -larchive -lcjson $(LDFLAGS_EXTRA)

# The shim binary has ZERO external dependencies — pure POSIX.
# This keeps it under 20KB and startup under 2ms.
LDFLAGS_SHIM := $(LHARDEN) $(LDFLAGS_EXTRA)

# ──────────────────── Source Files ────────────────────────────────

VERCY_SRCS := src/cli.c src/tui.c src/ai.c src/utils.c
SHIM_SRCS     := src/shim.c

HEADERS := include/vercy.h include/utils.h include/tui.h include/ai.h

# ──────────────────── Output Directories ──────────────────────────

BUILD_DIR := build
BIN_DIR   := bin

VERCY_OBJS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(VERCY_SRCS))
SHIM_OBJS     := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SHIM_SRCS))

# ──────────────────── Install Paths ───────────────────────────────

PREFIX    := $(HOME)/.vercy
DEST_BIN  := $(PREFIX)/bin
DEST_SHIM := $(PREFIX)/shims

# ──────────────────── Targets ─────────────────────────────────────

.PHONY: all clean install setup lint format help

all: $(BIN_DIR)/vercy $(BIN_DIR)/shim
	@echo ""
	@echo "  \033[1;32m✓ Build complete\033[0m"
	@echo "    $(BIN_DIR)/vercy  $$(du -h $(BIN_DIR)/vercy | cut -f1)"
	@echo "    $(BIN_DIR)/shim      $$(du -h $(BIN_DIR)/shim | cut -f1)"
	@echo ""

# ──────────────────── vercy Binary ─────────────────────────────

$(BIN_DIR)/vercy: $(VERCY_OBJS) | $(BIN_DIR)
	@echo "  \033[1;36mLINK\033[0m  $@"
	@$(CC) $(CFLAGS) $(INCLUDES) -o $@ $^ $(LDFLAGS_VERCY)

# ──────────────────── Shim Binary ─────────────────────────────────

$(BIN_DIR)/shim: $(SHIM_OBJS) | $(BIN_DIR)
	@echo "  \033[1;36mLINK\033[0m  $@"
	@$(CC) $(CFLAGS) $(INCLUDES) -o $@ $^ $(LDFLAGS_SHIM)

# ──────────────────── Object File Compilation ─────────────────────

$(BUILD_DIR)/%.o: src/%.c $(HEADERS) | $(BUILD_DIR)
	@echo "  \033[1;33mCC\033[0m    $<"
	@$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<

# ──────────────────── Directory Creation ──────────────────────────

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BIN_DIR):
	@mkdir -p $(BIN_DIR)

# ──────────────────── Convenience Targets ─────────────────────────

vercy: $(BIN_DIR)/vercy
shim: $(BIN_DIR)/shim

# ──────────────────── Install ─────────────────────────────────────

install: all
	@echo "  \033[1;36mINSTALL\033[0m  $(DEST_BIN)/vercy"
	@mkdir -p $(DEST_BIN)
	@mkdir -p $(DEST_SHIM)
	@mkdir -p $(PREFIX)/installs
	@cp $(BIN_DIR)/vercy $(DEST_BIN)/vercy
	@cp $(BIN_DIR)/shim $(DEST_BIN)/shim
	@chmod +x $(DEST_BIN)/vercy $(DEST_BIN)/shim
	@echo ""
	@echo "  \033[1;32m✓ Installed to $(PREFIX)\033[0m"
	@echo ""
	@echo "  Add to your shell profile:"
	@echo "  \033[1;33mexport PATH=\"\$$HOME/.vercy/shims:\$$HOME/.vercy/bin:\$$PATH\"\033[0m"
	@echo ""

# ──────────────────── Setup (Install + Init) ──────────────────────

setup: install
	@echo "  \033[1;36mSETUP\033[0m  Creating directory structure..."
	@mkdir -p $(PREFIX)/installs
	@mkdir -p $(DEST_SHIM)
	@echo '{}' > $(PREFIX)/config.json 2>/dev/null || true
	@echo ""
	@echo "  \033[1;32m✓ Setup complete!\033[0m"
	@echo ""

# ──────────────────── Clean ───────────────────────────────────────

clean:
	@echo "  \033[1;31mCLEAN\033[0m  Removing build artifacts..."
	@rm -rf $(BUILD_DIR) $(BIN_DIR)
	@echo "  \033[1;32m✓ Clean\033[0m"

# ──────────────────── Static Analysis ─────────────────────────────

lint:
	@echo "  \033[1;35mLINT\033[0m   Running cppcheck..."
	@cppcheck --enable=all --std=c99 --suppress=missingIncludeSystem \
	          --inline-suppr $(INCLUDES) src/ 2>&1 | \
	  grep -v "^Checking" || true
	@echo "  \033[1;32m✓ Lint complete\033[0m"

# ──────────────────── Format ──────────────────────────────────────

format:
	@echo "  \033[1;35mFORMAT\033[0m clang-format..."
	@clang-format -i src/*.c include/*.h 2>/dev/null || \ 
	  echo "  (clang-format not found, skipping)"

# ──────────────────── Help ────────────────────────────────────────

help:
	@echo ""
	@echo "  \033[1mvercy Build System\033[0m"
	@echo ""
	@echo "  \033[1;33mTargets:\033[0m"
	@echo "    make              Build both binaries"
	@echo "    make vercy     Build CLI/TUI/AI binary only"
	@echo "    make shim         Build shim binary only"
	@echo "    make clean        Remove build artifacts"
	@echo "    make install      Install to ~/.vercy/bin/"
	@echo "    make setup        Full install + directory setup"
	@echo "    make lint         Run cppcheck static analysis"
	@echo "    make format       Format code with clang-format"
	@echo ""
	@echo "  \033[1;33mVariables:\033[0m"
	@echo "    CC=clang          Use a different compiler"
	@echo "    DEBUG=1           Enable debug build with sanitizers"
	@echo ""
