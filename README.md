# vmanager — C-based Polyglot Toolchain Version Manager

> **Sub-millisecond** runtime/compiler switching for Node.js, Python, Go, Rust, and GCC — written in C99/POSIX, with an interactive TUI and AI-powered build diagnostics.

```
  ╔═══════════════════════════════════════════════╗
  ║   vmanager — Polyglot Toolchain Version Mgr   ║
  ║   v1.0.0  •  C99/POSIX  •  Sub-ms switching   ║
  ╚═══════════════════════════════════════════════╝
```

## ✨ Features

- **⚡ Sub-5ms Switching** — Compiled C shim with `execve()` process replacement. Zero child processes, zero memory overhead.
- **🔧 Multi-Tool Support** — Node.js, Python, Go, Rust, GCC — all managed through a single interface.
- **📁 Per-Directory Versions** — `.tool-versions` files let different projects use different versions automatically.
- **🖥 Interactive TUI** — ncurses-based dashboard for browsing and switching versions with arrow keys.
- **🤖 AI Diagnostics** — OpenAI / Ollama-powered build error analysis and automatic toolchain detection.
- **📦 Zero-Config Installation** — Downloads prebuilt binaries, extracts, and creates shims automatically.

## 🚀 Quick Start

### Prerequisites

```bash
# Debian/Ubuntu
sudo apt install build-essential libcurl4-openssl-dev \
  libarchive-dev libncurses-dev libcjson-dev

# macOS (Homebrew)
brew install curl libarchive ncurses cjson

# Fedora/RHEL
sudo dnf install gcc make libcurl-devel libarchive-devel \
  ncurses-devel cjson-devel

# Arch Linux
sudo pacman -S base-devel curl libarchive ncurses cjson
```

### Build & Install

```bash
git clone <repo-url> vmanager
cd vmanager
chmod +x scripts/setup.sh
./scripts/setup.sh
```

Or manually:

```bash
make
make install
export PATH="$HOME/.vmanager/shims:$HOME/.vmanager/bin:$PATH"
```

### Usage

```bash
# Install a tool version
vmanager install node 20.11.0

# Set the active version for current directory
vmanager set node 20.11.0

# List installed tools and versions
vmanager list

# Launch interactive TUI dashboard
vmanager tui

# AI-powered build error diagnosis
make 2>&1 | vmanager ai diagnose

# AI-powered project scanning
cd myproject && vmanager ai scan
```

## 📁 Directory Structure

```
~/.vmanager/
├── bin/
│   ├── vmanager          # Main CLI binary
│   └── shim              # Lightweight proxy binary
├── shims/                # Symlinks → shim binary
│   ├── node → ../bin/shim
│   ├── npm → ../bin/shim
│   ├── python3 → ../bin/shim
│   ├── go → ../bin/shim
│   └── gcc → ../bin/shim
├── installs/             # Isolated version storage
│   ├── node/
│   │   ├── 18.19.0/
│   │   └── 20.11.0/
│   ├── python3/
│   │   └── 3.12.1/
│   └── go/
│       └── 1.22.0/
└── config.json           # Global configuration
```

## ⚙️ How It Works

### Shim Architecture

When you run `node app.js`, the shell finds `~/.vmanager/shims/node` in your PATH. This is a symlink to `~/.vmanager/bin/shim` — a tiny (<20KB) compiled C binary that:

1. **Inspects `argv[0]`** → determines "node" was invoked
2. **Walks CWD upward** → finds `.tool-versions` with `node 20.11.0`
3. **Constructs the path** → `~/.vmanager/installs/node/20.11.0/bin/node`
4. **Calls `execve()`** → replaces itself with the real Node.js binary

The shim never forks or spawns child processes. `execve()` atomically replaces the process image, so the calling shell sees the same PID, the same stdin/stdout/stderr, and the same exit code.

### Version Resolution Order

1. `.tool-versions` in current directory
2. `.tool-versions` in parent directories (up to `/`)
3. Global default in `~/.vmanager/config.json`
4. System fallback (uses PATH, skipping shims dir)

## 🤖 AI Module

Configure the AI backend:

```bash
# Use Ollama (local, default, no API key needed)
export VMANAGER_AI_BACKEND=ollama
export VMANAGER_AI_MODEL=llama3

# Use OpenAI (requires API key)
export VMANAGER_AI_BACKEND=openai
export VMANAGER_AI_KEY=sk-...
export VMANAGER_AI_MODEL=gpt-4o-mini

# Use Remote Ollama (e.g., on another PC in your network)
export VMANAGER_AI_BACKEND=ollama
export VMANAGER_AI_MODEL=qwen2.5-coder:3b
export VMANAGER_AI_ENDPOINT=http://192.168.1.100:11434/api/generate
```

Or add to `~/.vmanager/config.json`:

```json
{
  "ai": {
    "backend": "ollama",
    "model": "qwen2.5-coder:3b",
    "endpoint": "http://192.168.1.100:11434/api/generate",
    "api_key": ""
    "endpoint": "http://localhost:11434/api/generate"
  }
}
```

## 🏗 Development

```bash
# Debug build with AddressSanitizer
make DEBUG=1

# Static analysis
make lint

# Code formatting
make format

# Clean build
make clean && make all
```

### Source Layout

| File | Purpose | Dependencies |
|------|---------|--------------|
| `src/shim.c` | POSIX shim execution engine | **None** (pure POSIX) |
| `src/cli.c` | CLI command router + `main()` | libcurl |
| `src/tui.c` | ncurses interactive dashboard | libncurses |
| `src/ai.c` | AI assistant (OpenAI/Ollama) | libcurl, cJSON |
| `src/utils.c` | File I/O, downloads, extraction | libcurl, libarchive |

## 📝 License

MIT License. See [LICENSE](LICENSE) for details.
