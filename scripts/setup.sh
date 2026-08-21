#!/bin/bash
# ═══════════════════════════════════════════════════════════════════
#  vercy setup script
# ═══════════════════════════════════════════════════════════════════
#  Verifies dependencies, builds vercy, and configures the shell.
#
#  Usage:
#    chmod +x scripts/setup.sh
#    ./scripts/setup.sh
# ═══════════════════════════════════════════════════════════════════

set -e

# Colors
RED='\033[1;31m'
GREEN='\033[1;32m'
YELLOW='\033[1;33m'
CYAN='\033[1;36m'
RESET='\033[0m'
BOLD='\033[1m'

echo ""
echo -e "  ${CYAN}╔═══════════════════════════════════════════════╗${RESET}"
echo -e "  ${CYAN}║${RESET}   ${BOLD}vercy${RESET} — Setup Script                     ${CYAN}║${RESET}"
echo -e "  ${CYAN}╚═══════════════════════════════════════════════╝${RESET}"
echo ""

# ──────────────────── Check Dependencies ──────────────────────────

echo -e "  ${BOLD}Checking dependencies...${RESET}"
echo ""

MISSING=0

check_dep() {
    local name=$1
    local pkg=$2
    local check=$3

    if eval "$check" > /dev/null 2>&1; then
        echo -e "    ${GREEN}✓${RESET} $name"
    else
        echo -e "    ${RED}✗${RESET} $name ${YELLOW}(install: $pkg)${RESET}"
        MISSING=1
    fi
}

check_dep "gcc" "gcc / build-essential" "gcc --version"
check_dep "make" "make / build-essential" "make --version"
check_dep "libcurl" "libcurl4-openssl-dev" "pkg-config --exists libcurl"
check_dep "libarchive" "libarchive-dev" "pkg-config --exists libarchive"
check_dep "ncurses" "libncurses-dev" "pkg-config --exists ncurses"
check_dep "cJSON" "libcjson-dev" "pkg-config --exists libcjson"

echo ""

if [ "$MISSING" -eq 1 ]; then
    echo -e "  ${RED}Missing dependencies detected.${RESET}"
    echo ""
    echo -e "  ${BOLD}Install on Debian/Ubuntu:${RESET}"
    echo -e "    ${YELLOW}sudo apt install build-essential libcurl4-openssl-dev \\"
    echo -e "      libarchive-dev libncurses-dev libcjson-dev${RESET}"
    echo ""
    echo -e "  ${BOLD}Install on macOS (Homebrew):${RESET}"
    echo -e "    ${YELLOW}brew install curl libarchive ncurses cjson${RESET}"
    echo ""
    echo -e "  ${BOLD}Install on Fedora/RHEL:${RESET}"
    echo -e "    ${YELLOW}sudo dnf install gcc make libcurl-devel libarchive-devel \\"
    echo -e "      ncurses-devel cjson-devel${RESET}"
    echo ""
    echo -e "  ${BOLD}Install on Arch Linux:${RESET}"
    echo -e "    ${YELLOW}sudo pacman -S base-devel curl libarchive ncurses cjson${RESET}"
    echo ""
    read -p "  Continue anyway? [y/N] " -n 1 -r
    echo ""
    if [[ ! $REPLY =~ ^[Yy]$ ]]; then
        echo -e "  ${RED}Aborted.${RESET}"
        exit 1
    fi
fi

# ──────────────────── Build ───────────────────────────────────────

echo -e "  ${BOLD}Building vercy...${RESET}"
echo ""

make clean
make all

echo ""

# ──────────────────── Install ─────────────────────────────────────

echo -e "  ${BOLD}Installing to ~/.vercy/...${RESET}"
echo ""

make setup

# ──────────────────── Shell Configuration ─────────────────────────

SHELL_RC=""
if [ -f "$HOME/.zshrc" ]; then
    SHELL_RC="$HOME/.zshrc"
elif [ -f "$HOME/.bashrc" ]; then
    SHELL_RC="$HOME/.bashrc"
elif [ -f "$HOME/.bash_profile" ]; then
    SHELL_RC="$HOME/.bash_profile"
fi

PATH_LINE='export PATH="$HOME/.vercy/shims:$HOME/.vercy/bin:$PATH"'

if [ -n "$SHELL_RC" ]; then
    if grep -q "\.vercy" "$SHELL_RC" 2>/dev/null; then
        echo -e "  ${GREEN}✓${RESET} PATH already configured in $SHELL_RC"
    else
        echo ""
        read -p "  Add vercy to PATH in $SHELL_RC? [Y/n] " -n 1 -r
        echo ""
        if [[ ! $REPLY =~ ^[Nn]$ ]]; then
            echo "" >> "$SHELL_RC"
            echo "# vercy — polyglot toolchain version manager" >> "$SHELL_RC"
            echo "$PATH_LINE" >> "$SHELL_RC"
            echo -e "  ${GREEN}✓${RESET} Added to $SHELL_RC"
            echo -e "  ${YELLOW}Run: source $SHELL_RC${RESET}"
        fi
    fi
else
    echo -e "  ${YELLOW}⚠${RESET} Could not detect shell config file."
    echo -e "  Add manually: ${YELLOW}$PATH_LINE${RESET}"
fi

echo ""
echo -e "  ${GREEN}╔═══════════════════════════════════════════════╗${RESET}"
echo -e "  ${GREEN}║   ✓ vercy setup complete!                     ║${RESET}"
echo -e "  ${GREEN}╚═══════════════════════════════════════════════╝${RESET}"
echo ""
echo -e "  ${BOLD}Quick start:${RESET}"
echo -e "    vercy install node 20.11.0"
echo -e "    vercy set node 20.11.0"
echo -e "    node --version"
echo ""
echo -e "  ${BOLD}Interactive dashboard:${RESET}"
echo -e "    vercy tui"
echo ""
