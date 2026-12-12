# AltoriaPlay + RoCRAFTERO AI Assistant

Two independent products, one HTTP API server, one native Studio engine.

- **RoCRAFTERO AI Assistant** — `/ai-assistant-service/*` — brand-owned by RoCRAFTERO Corp.
  Serves every current and future RoCRAFTERO product. It is **not** part of AltoriaPlay
  and cannot be called through AltoriaPlay routes.
- **AltoriaPlay** — `/altoriaplay-service/*` — a social + game-creation platform with
  the **Bricks** economy, forums, groups, chat, catalog, and game publishing.
- **Altoria Studio** — `studio/` — a native C++20 editor with Vulkan/OpenGL backends that
  writes `.ATPF`, `.ATPM`, and `.ATXM` files and publishes places to AltoriaPlay over HTTP.

---

## Table of contents

1. [Repository layout](#1--repository-layout)
2. [Backend — quick start](#2--backend--quick-start)
3. [Studio Engine — prerequisites](#3--studio-engine--prerequisites)
4. [Studio Engine — build on Linux](#4--studio-engine--build-on-linux)
5. [Studio Engine — build on Windows](#5--studio-engine--build-on-windows)
6. [Verifying the build](#6--verifying-the-build)
7. [Building release binaries](#7--building-release-binaries)
8. [Configuration](#8--configuration)
9. [Feature flags](#9--feature-flags)
10. [Admin access](#10--admin-access-altoriaplay-only)
11. [Storage backends](#11--storage-backends)
12. [File formats](#12--file-formats)
13. [API surface](#13--api-surface)
14. [Publishing from the Studio](#14--publishing-from-the-studio)
15. [Troubleshooting](#15--troubleshooting)

---

## 1 · Repository layout

```text
altoriaplay/
├── config.json # Infrastructure + boot-time defaults
├── go.mod
├── cmd/server/main.go # API entry point
├── internal/
│ ├── config/ # config.json loader
│ ├── store/ # SQLite/PostgreSQL/MySQL + migrations
│ ├── auth/ # DB-backed opaque tokens
│ ├── formats/ # ATPF / ATPM / ATXM codecs
│ └── handlers/ # HTTP handlers per domain
└── studio/ # C++20 editor
├── CMakeLists.txt
└── src/
├── main.cpp
├── render/ # Vulkan + OpenGL backends
├── formats/ # ATPF / ATPM I/O
├── publish/ # HTTP publishing to AltoriaPlay
└── tools/ # Editor tools
```

---

## 2 · Backend — quick start

Prerequisites: **Go 1.22 or newer**. No C toolchain is required — the SQLite driver
(`modernc.org/sqlite`) is pure Go.

### Linux / macOS

```bash
go mod tidy
TOKEN_SECRET=$(openssl rand -hex 32) go run ./cmd/server
```

### Windows (PowerShell)

```powershell
go mod tidy
$env:TOKEN_SECRET = -join ((1..64) | ForEach-Object { '{0:x}' -f (Get-Random -Max 16) })
go run ./cmd/server
```

The server listens on :8080 by default and logs every request. Health check:

```bash
curl -s http://localhost:8080/ai-assistant-service/info | jq
```

Secrets live in environment variables (TOKEN_SECRET, later AI_API_KEY). Everything
else lives in `config.json`, which is only used to seed the platform_settings table
on first boot. Admin edits made via `/altoriaplay-service/admin/settings` persist across
restarts because the seeder uses INSERT OR IGNORE.

## 3 · Studio Engine — prerequisites

The Studio is a C++20 application. The build is designed so that missing optional
dependencies do not break it — if Vulkan or GLFW is absent, the studio still compiles and
runs in headless mode (useful for CI and scripted publishing).

| Dependency | Purpose | Required? |
| --- | --- | --- |
| CMake ≥ 3.24 | Build system | Yes |
| C++20 compiler | MSVC 2022 / GCC 12+ / Clang 16+ | Yes |
| libcurl | HTTP publishing to the AltoriaPlay API | Yes |
| Vulkan loader (+ optional SDK) | Preferred rendering backend | Optional — falls back to OpenGL |
| OpenGL 4.5 + GLFW 3.3+ | Fallback rendering backend | Optional — falls back to headless |
| Jolt Physics | Optional production physics backend | Optional |
| ENet | Optional production networking backend | Optional |

## Physics + networking dependencies (optional)

Altoria Studio can use Jolt Physics and ENet when they are available at CMake
configuration time. Both dependencies are optional. If either library is missing,
the Studio uses its built-in fallback, so the project can still be built without
installing them.

| Library | Enables | Detection |
| --- | --- | --- |
| **Jolt Physics** | Production-grade rigid-body physics | `find_package(Jolt CONFIG)` |
| **ENet** | Reliable UDP networking | `pkg-config enet` |

The active backends are printed to the console at startup. For example, when the
optional libraries are not detected:

```text
Physics backend: Built-in
Network backend: TCP
```

When the corresponding optional libraries are detected, the output reports
`Jolt` and `ENet` instead.

The built-in physics implementation supports spheres and axis-aligned bounding
boxes (AABBs), gravity, ground collision, and impulse-based collision resolution.
This is sufficient for demonstration scenes and editor previews.

The built-in networking implementation uses non-blocking TCP with length-prefixed
message framing. ENet provides the optional reliable UDP networking backend.

### Installing the optional libraries

**Debian / Ubuntu**

```bash
sudo apt update
sudo apt install -y libenet-dev
```

Jolt Physics can be built from source:

```bash
git clone https://github.com/jrouwe/JoltPhysics.git
cd JoltPhysics/Build
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DTARGET_HELLO_WORLD=OFF
cmake --build build -j"$(nproc)"
sudo cmake --install build
```

**Fedora**

```bash
sudo dnf install enet-devel
```

**Arch Linux**

```bash
sudo pacman -S enet
```

**Windows (vcpkg)**

```bat
C:\vcpkg\vcpkg install enet:x64-windows
```

Jolt Physics is not available through the vcpkg installation command shown above.
Build it from source and make its CMake package configuration available through
`CMAKE_PREFIX_PATH`.

After installing either dependency, configure the Studio again and rebuild it:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

When CMake detects the libraries, its configuration output should include the
corresponding messages:

```text
-- Altoria: Jolt Physics found, enabling Jolt backend
-- Altoria: ENet found, enabling ENet backend
```

### Trying the new modules

Run the physics demonstration:

```bash
./build/altoria-studio --physics-demo
```

Example output when the built-in physics backend is active:

```text
Physics backend: Built-in
After 10s:
  ball y = 0.500 (expected ~0.5)
  box  y = 0.500
```

Start a networking server in one terminal:

```bash
./build/altoria-studio --network-server 7777
```

Example server output:

```text
Network backend: TCP
Listening on :7777 — Ctrl+C to stop
```

Connect from a second terminal:

```bash
./build/altoria-studio --network-connect 127.0.0.1:7777
```

Example client output:

```text
Network backend: TCP
[msg] hello from Altoria Studio
```

The exact output may differ depending on which optional libraries were detected
and how the application reports its startup status.

### Which backend is active?

| Console output | Meaning |
| --- | --- |
| `Physics backend: Jolt` | Jolt Physics was detected and linked. |
| `Physics backend: Built-in` | The built-in physics fallback is active. |
| `Network backend: ENet` | ENet was detected and linked. |
| `Network backend: TCP` | The built-in TCP networking fallback is active. |

## 4 · Studio Engine — build on Linux

### Debian / Ubuntu 22.04+ / Linux Mint / Pop!_OS

```bash
sudo apt update
sudo apt install -y build-essential cmake pkg-config git \
    libcurl4-openssl-dev \
    libglfw3-dev libgl1-mesa-dev \
    libvulkan-dev vulkan-tools
```

libvulkan-dev provides the loader headers. For real GPU rendering you also need your
vendor driver: mesa-vulkan-drivers (AMD/Intel) or nvidia-driver-535+ (NVIDIA).

### Fedora 39+ / RHEL 9 / Rocky 9

```bash
sudo dnf install -y gcc-c++ cmake make git \
    libcurl-devel \
    glfw-devel mesa-libGL-devel \
    vulkan-loader-devel vulkan-tools
```

### Arch / Manjaro

```bash
sudo pacman -S --needed base-devel cmake git \
    curl \
    glfw mesa \
    vulkan-icd-loader vulkan-headers vulkan-tools
```

### Build

```bash
cd studio
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DALTORIA_USE_VULKAN=ON \
      -DALTORIA_USE_OPENGL=ON
cmake --build build -j"$(nproc)"
./build/altoria-studio --help
```

### Disable a backend

```bash
# OpenGL only
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DALTORIA_USE_VULKAN=OFF -DALTORIA_USE_OPENGL=ON
```

```bash
# Headless only (no renderer)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DALTORIA_USE_VULKAN=OFF -DALTORIA_USE_OPENGL=OFF
```

### Optional: LunarG Vulkan SDK

Download from https://vulkan.lunarg.com/sdk/home#linux

Source the environment file: source ~/vulkan/1.x.x.x/setup-env.sh

Re-run CMake — it will pick up VULKAN_SDK automatically.

## 5 · Studio Engine — build on Windows

Two supported toolchains. MSVC + vcpkg is recommended.

### A · MSVC 2022 + vcpkg

Install Visual Studio 2022 with the Desktop development with C++ workload.

Clone and bootstrap vcpkg:

```bat
git clone https://github.com/microsoft/vcpkg C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat
```

Install the native dependencies:

```bat
C:\vcpkg\vcpkg install curl:x64-windows glfw3:x64-windows vulkan:x64-windows
```

Configure and build from a Developer PowerShell for VS 2022:

```powershell
cd studio
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
      -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
      -DCMAKE_BUILD_TYPE=Release `
      -DALTORIA_USE_VULKAN=ON `
      -DALTORIA_USE_OPENGL=ON

cmake --build build --config Release -j
.\build\Release\altoria-studio.exe --help
```

Publish a place:

```powershell
.\build\Release\altoria-studio.exe `
    --open C:\places\myplace.atpf `
    --publish 1 $env:TOKEN `
    --headless
```

### B · MinGW-w64 + MSYS2 (UCRT64)

Install MSYS2 from https://www.msys2.org/ and open the MSYS2 UCRT64 shell.

Install the toolchain and libraries:

```bash
pacman -S --needed \
    mingw-w64-ucrt-x86_64-gcc \
    mingw-w64-ucrt-x86_64-cmake \
    mingw-w64-ucrt-x86_64-make \
    mingw-w64-ucrt-x86_64-pkgconf \
    mingw-w64-ucrt-x86_64-curl \
    mingw-w64-ucrt-x86_64-glfw \
    mingw-w64-ucrt-x86_64-vulkan-loader \
    mingw-w64-ucrt-x86_64-vulkan-headers
```

Build:

```bash
cd studio
cmake -S . -B build -G "MinGW Makefiles" \
      -DCMAKE_BUILD_TYPE=Release \
      -DALTORIA_USE_VULKAN=ON \
      -DALTORIA_USE_OPENGL=ON
cmake --build build -j"$(nproc)"
./build/altoria-studio.exe --help
```

The produced exe loads libcurl.dll, glfw3.dll, vulkan-1.dll, and
libgcc_s_seh-1.dll from C:\msys64\ucrt64\bin. Add that folder to PATH
or copy the DLLs next to altoria-studio.exe.

### C · Windows — headless only

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
      -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
      -DALTORIA_USE_VULKAN=OFF `
      -DALTORIA_USE_OPENGL=OFF

cmake --build build --config Release -j
```

## 6 · Verifying the build

Linux / MSYS2
```bash
./build/altoria-studio --backend vulkan --new Demo --save demo.atpf
./build/altoria-studio --open demo.atpf --save demo.atpm
```

Windows (MSVC)
```powershell
.\build\Release\altoria-studio.exe --backend opengl --new Demo --save demo.atpf
```

Expected output on success:

```text
Using Vulkan backend.
```

or

```text
Using OpenGL backend.
```

If you see No renderer available. and you are not using --headless, check that:

the Vulkan loader (vulkan-1.dll / libvulkan.so.1) is on the DLL/so search path;

GLFW is installed and its DLL/so is on the search path;

the GPU driver is up to date.

## 7 · Building release binaries

This section produces a shippable folder for each OS: a single self-contained
binary plus the config.json file it reads at startup.

### Backend server binary

The Go backend compiles to a single binary with no external runtime dependencies.
modernc.org/sqlite is pure Go, so no CGO and no C toolchain are required.

#### Linux

```bash
CGO_ENABLED=0 go build \
  -trimpath \
  -ldflags="-s -w" \
  -o dist/linux/altoriaplay-server \
  ./cmd/server
```

#### Windows (PowerShell)

```powershell
go build -trimpath -ldflags="-s -w" `
  -o dist\windows\altoriaplay-server.exe `
  .\cmd\server
```

#### Cross-compiling from any host

```bash
# Linux amd64 → Windows amd64
GOOS=windows GOARCH=amd64 CGO_ENABLED=0 go build \
  -trimpath -ldflags="-s -w" \
  -o dist/windows/altoriaplay-server.exe ./cmd/server

# Linux amd64 → Linux arm64 (Raspberry Pi, cloud ARM)
GOOS=linux GOARCH=arm64 CGO_ENABLED=0 go build \
  -trimpath -ldflags="-s -w" \
  -o dist/linux-arm64/altoriaplay-server ./cmd/server

# Linux amd64 → macOS arm64 (Apple Silicon)
GOOS=darwin GOARCH=arm64 CGO_ENABLED=0 go build \
  -trimpath -ldflags="-s -w" \
  -o dist/darwin-arm64/altoriaplay-server ./cmd/server
```

#### Build flags

CGO_ENABLED=0	Fully static binary — runs on any distro without glibc version issues
-trimpath	Strips your local filesystem paths out of the binary
-ldflags="-s -w"	Drops DWARF debug info and the symbol table (~30% smaller)
Typical size: ~18 MB (Linux amd64, stripped).

### Version stamping

```go
var Version = "dev" // overridden at build time
```

and build with -ldflags="-s -w -X main.Version=v1.2.0".

### Shipping `config.json` with the binary

The binary reads `config.json` from its current working directory at startup
(override with `CONFIG_PATH`). The cleanest distribution is one folder per OS
containing both files:

```text
altoriaplay-server-linux/
├── altoriaplay-server          ← the binary (chmod +x)
└── config.json                 ← edit me before deploying
text
altoriaplay-server-windows/
├── altoriaplay-server.exe
└── config.json
```

### Build the distribution folders

```bash
mkdir -p dist/linux
CGO_ENABLED=0 go build -trimpath -ldflags="-s -w" \
  -o dist/linux/altoriaplay-server ./cmd/server
cp config.json dist/linux/
chmod +x dist/linux/altoriaplay-server
```

```powershell
New-Item -ItemType Directory -Force dist\windows | Out-Null
go build -trimpath -ldflags="-s -w" `
  -o dist\windows\altoriaplay-server.exe .\cmd\server
Copy-Item config.json dist\windows\
```

### Run the server

```bash
cd dist/linux && ./altoriaplay-server
```

```powershell
cd dist\windows; .\altoriaplay-server.exe
```

### Overriding the config location

| Environment variable | Default | Purpose |
| --- | --- | --- |
| CONFIG_PATH | ./config.json | Path to the config file |
| DB_PATH | value from config.json (./altoria.db) | SQLite file location |
| TOKEN_SECRET | required | Opaque-token secret; 64 hex chars recommended |

### Linux system-wide install (systemd)

```bash
sudo mkdir -p /opt/altoriaplay /var/lib/altoriaplay
sudo cp altoriaplay-server /opt/altoriaplay/
sudo cp config.json       /opt/altoriaplay/

sudo tee /etc/systemd/system/altoriaplay.service >/dev/null <<'EOF'
[Unit]
Description=AltoriaPlay API server
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=altoriaplay
Group=altoriaplay
WorkingDirectory=/opt/altoriaplay
Environment=CONFIG_PATH=/opt/altoriaplay/config.json
Environment=DB_PATH=/var/lib/altoriaplay/altoria.db
Environment=TOKEN_SECRET=replace-with-64-hex-chars
ExecStart=/opt/altoriaplay/altoriaplay-server
Restart=on-failure
RestartSec=5s

[Install]
WantedBy=multi-user.target
EOF
```

sudo useradd -r -s /usr/sbin/nologin altoriaplay || true
sudo chown -R altoriaplay:altoriaplay /var/lib/altoriaplay /opt/altoriaplay
sudo systemctl daemon-reload
sudo systemctl enable --now altoriaplay
sudo journalctl -u altoriaplay -f
### Windows service (NSSM)

```powershell
nssm install AltoriaPlay "C:\AltoriaPlay\altoriaplay-server.exe"
nssm set AltoriaPlay AppDirectory "C:\AltoriaPlay"
nssm set AltoriaPlay AppEnvironmentExtra `
    "CONFIG_PATH=C:\AltoriaPlay\config.json" `
    "DB_PATH=C:\AltoriaPlay\altoria.db" `
    "TOKEN_SECRET=<64-hex-chars>"
nssm set AltoriaPlay Start SERVICE_AUTO_START
nssm start AltoriaPlay
```

### What happens without `config.json`

The server does not fail if config.json is missing — it falls back to the
built-in defaults in internal/config/config.go. That behaviour is deliberate so a
broken deployment can be recovered by deleting the file. For production, always ship
a real config.json so you control admin lists, feature flags, the AI assistant
prompt, upload limits, and registration policy.

### Embedding `config.json` (optional, single-file mode)

```bash
cp config.json cmd/server/config.default.json
```

Edit cmd/server/main.go:

```go
import _ "embed"

//go:embed config.default.json
var embeddedConfig []byte

func main() {
    cfgPath := envOr("CONFIG_PATH", "./config.json")
    if _, err := os.Stat(cfgPath); os.IsNotExist(err) {
        _ = os.WriteFile(cfgPath, embeddedConfig, 0644)
    }
    // …rest unchanged
```

}
Trade-off: single-file deployment vs. rebuilding to change the default config.

### Studio engine binaries

Linux: studio/build/altoria-studio

Windows MSVC: studio/build/Release/altoria-studio.exe

Windows MinGW: studio/build/altoria-studio.exe

The Studio does not read config.json — publishing is controlled by --api,
--publish, and --backend CLI flags.

### Portable Windows MinGW build

```bash
# In MSYS2 UCRT64 shell, from studio/build/
cp /ucrt64/bin/libcurl-4.dll         .
cp /ucrt64/bin/glfw3.dll             .
cp /ucrt64/bin/libgcc_s_seh-1.dll    .
cp /ucrt64/bin/libstdc++-6.dll       .
cp /ucrt64/bin/libwinpthread-1.dll   .
# vulkan-1.dll comes from the GPU driver; do not bundle it
```

### One-shot release script

Save this as release.sh at the repo root:

```bash
#!/usr/bin/env bash
set -euo pipefail

VERSION="${1:-dev}"
OUT="dist"
rm -rf "$OUT"
mkdir -p "$OUT"

build_backend() {
  local goos="$1" goarch="$2" name="$3"
  local dir="$OUT/$name"
  mkdir -p "$dir"
  echo "→ backend $goos/$goarch"
  GOOS="$goos" GOARCH="$goarch" CGO_ENABLED=0 go build \
    -trimpath \
    -ldflags="-s -w -X main.Version=$VERSION" \
    -o "$dir/altoriaplay-server" \
    ./cmd/server
  if [ "$goos" = "windows" ]; then
    mv "$dir/altoriaplay-server" "$dir/altoriaplay-server.exe"
  fi
  cp config.json "$dir/"
  ( cd "$dir" && zip -qr "../altoriaplay-server-$name-$VERSION.zip" . )
}

build_backend linux   amd64 linux-x86_64
build_backend linux   arm64 linux-arm64
build_backend windows amd64 windows-x86_64
build_backend darwin  arm64 macos-arm64

echo
echo "Artifacts:"
ls -1 "$OUT"/*.zip
```

#### Run

```bash
chmod +x release.sh
./release.sh v1.2.0
```

#### Result

```text
dist/
├── altoriaplay-server-linux-x86_64-v1.2.0.zip
├── altoriaplay-server-linux-arm64-v1.2.0.zip
├── altoriaplay-server-windows-x86_64-v1.2.0.zip
└── altoriaplay-server-macos-arm64-v1.2.0.zip
```

Each zip contains altoriaplay-server(.exe) plus config.json.

### PowerShell equivalent

```powershell
$Version = if ($args[0]) { $args[0] } else { "dev" }
Remove-Item -Recurse -Force dist -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force dist | Out-Null

function Build-Backend($goos, $goarch, $name) {
    $dir = "dist\$name"
    New-Item -ItemType Directory -Force $dir | Out-Null
    Write-Host "-> backend $goos/$goarch"
    $env:GOOS = $goos; $env:GOARCH = $goarch; $env:CGO_ENABLED = "0"
    $exe = if ($goos -eq "windows") { "altoriaplay-server.exe" } else { "altoriaplay-server" }
    go build -trimpath -ldflags="-s -w -X main.Version=$Version" `
        -o "$dir\$exe" .\cmd\server
    Copy-Item config.json $dir
    Remove-Item Env:GOOS, Env:GOARCH, Env:CGO_ENABLED
    Compress-Archive -Path "$dir\*" -DestinationPath "dist\altoriaplay-server-$name-$Version.zip" -Force
}

Build-Backend linux   amd64 linux-x86_64
Build-Backend linux   arm64 linux-arm64
Build-Backend windows amd64 windows-x86_64
Build-Backend darwin  arm64 macos-arm64

Get-ChildItem dist\*.zip | Select-Object Name, Length
```

## 8 · Configuration

All infrastructure and boot-time defaults live in `config.json`. There are two
independent top-level sections — altoriaplay and ai_assistant — so the assistant
and the platform can never leak into each other.

```jsonc
{
  "server":   { "listen": ":8080", ... },
  "database": { "driver": "sqlite", "dsn": "./altoria.db", ... },
  "auth":     { "token_ttl_hours": 24, "bcrypt_cost": 12, ... },

  "altoriaplay": {
    "brand_name": "AltoriaPlay",
    "economy": { "currency_name": "Bricks", "starting_balance": 100, ... },
    ...
  },

  "ai_assistant": {
    "brand_name": "RoCRAFTERO AI Assistant",
    "owner": "RoCRAFTERO Corp",
    "system_prompt": "You are the RoCRAFTERO AI Assistant, ..."
  }
}
```

Precedence (highest wins):

Environment variables — LISTEN, DB_PATH, DB_DRIVER, TOKEN_SECRET, CONFIG_PATH

Values already in the platform_settings DB table (edited via the admin API)

config.json

Hard-coded defaults in internal/config/config.go

Secrets (`TOKEN_SECRET`, future `AI_API_KEY`) are only read from env, never from
config.json, so the file can safely be committed to version control.

## 9 · Feature flags

Every AltoriaPlay domain — and the AI assistant itself — can be toggled in `config.json`.
Disabled features return HTTP 503 with a clear English message. Evaluated at boot,
so enabled features incur zero per-request overhead.

```jsonc
{
  "altoriaplay": {
    "features": {
      "auth":             true,
      "registration":     true,
      "users":            true,
      "inventory":        true,
      "presence":         true,
      "friends":          true,
      "chat":             true,
      "catalog":          true,
      "economy":          true,
      "codes_redemption": true,
      "games":            true,
      "forums":           true,
      "groups":           true,
      "admin":            true
    }
  },
  "ai_assistant": {
    "enabled": true
  }
}
```

### Behaviour

Boot-time master switch. Edit the file and restart.

Layered with DB flags. platform_settings.registration_open and
economy_enabled are runtime admin toggles. Both must be true to allow the feature.

Composite endpoints: POST /catalog/{id}/purchase needs catalog and
economy. POST /codes/redeem needs codes_redemption and inventory.

auth is structural. Disabling it blocks login and token issuance.

registration is independent of auth. You can stop new signups while keeping
existing users logged in.

### Querying the current state

```bash
curl -s http://localhost:8080/altoriaplay-service/features | jq
```

```json
{
  "ok": true,
  "data": {
    "auth": true, "registration": true, "users": true, "inventory": true,
    "presence": true, "friends": true, "chat": true, "catalog": true,
    "economy": true, "codes_redemption": true, "games": true,
    "forums": true, "groups": true, "admin": true
  }
}
```

### Example: maintenance mode

```jsonc
"features": {
  "auth": true, "registration": false, "users": true, "inventory": true,
  "presence": true, "friends": false, "chat": false, "catalog": true,
  "economy": false, "codes_redemption": false, "games": true,
  "forums": false, "groups": false, "admin": true
}
```

## 10 · Admin access (AltoriaPlay only)

Administrator rights are declared in config.json under altoriaplay.admin.
Nothing here touches the RoCRAFTERO AI Assistant.

```jsonc
"admin": {
  "usernames": ["root", "admin"],
  "user_ids": [],
  "bootstrap_first_user_as_admin": true,
  "sync_on_startup": true,
  "allow_runtime_grants": true
}
```

### Field reference

usernames	Case-insensitive. Promoted at registration and on boot. Cannot be demoted via API.
user_ids	Same, but matched by ID.
bootstrap_first_user_as_admin	If the DB has zero users, the first registration becomes admin.
sync_on_startup	Promotes every listed user on every boot. Never demotes.
allow_runtime_grants	If false, grant / revoke return 403.
### How a user becomes admin

Config username match

Config user-id match

First-user bootstrap (if enabled)

Runtime grant via API (if enabled)

### Sync-on-startup rule

```sql
UPDATE users SET is_admin=1 WHERE LOWER(username)=LOWER(?);  -- per config username
UPDATE users SET is_admin=1 WHERE id=?;                       -- per config user_id
```

Promotes only, never demotes. Removing a username from config does not revoke
admin from the existing account.

### Endpoints

| Method | Path | Auth | Purpose |
| --- | --- | --- | --- |
| GET | /altoriaplay-service/admin/admins | admin | List every admin |
| POST | /altoriaplay-service/admin/admins/{id}/grant | admin | Promote a user |
| POST | /altoriaplay-service/admin/admins/{id}/revoke | admin | Demote a user (unless protected) |

### Guards

Caller must be admin.

features.admin must be true.

allow_runtime_grants must be true.

revoke refuses on config-protected users or on the caller themselves.

### Example: fresh deployment

```bash
rm -f altoria.db
TOKEN_SECRET=$(openssl rand -hex 32) go run ./cmd/server &

curl -sX POST http://localhost:8080/altoriaplay-service/auth/register \
  -d '{"username":"alice","email":"alice@example.com","password":"hunter22"}'
# → {"ok":true,"data":{"user_id":1,"token":"…","is_admin":true}}
```

### Example: runtime grant

```bash
ADMIN_TOKEN="…"
BOB_ID=7

curl -sX POST "http://localhost:8080/altoriaplay-service/admin/admins/$BOB_ID/grant" \
  -H "Authorization: Bearer $ADMIN_TOKEN"

curl -s http://localhost:8080/altoriaplay-service/admin/admins \
  -H "Authorization: Bearer $ADMIN_TOKEN" | jq
```

### Example: revoke is refused for config-protected accounts

```bash
curl -sX POST "http://localhost:8080/altoriaplay-service/admin/admins/1/revoke" \
  -H "Authorization: Bearer $ADMIN_TOKEN" | jq
# → { "error": "this user is admin by config and cannot be revoked" }
```

### Locking down grants for production

```jsonc
"allow_runtime_grants": false
```

Every grant / revoke returns 403. Edit admin.usernames and restart to promote
the intended accounts.

## 11 · Storage backends

Default is SQLite. To switch to PostgreSQL or MySQL:

Edit `config.json`:

```jsonc
{ "database": { "driver": "postgres", "dsn": "postgres://user:pass@host/db" } }
```

Import the driver in internal/store/store.go:

```go
import _ "github.com/jackc/pgx/v5/stdlib"   // postgres
// or
import _ "github.com/go-sql-driver/mysql"   // mysql
```

Adjust migrate() DDL: INTEGER PRIMARY KEY AUTOINCREMENT →
BIGSERIAL PRIMARY KEY (Postgres) or BIGINT AUTO_INCREMENT PRIMARY KEY (MySQL);
INTEGER → BIGINT.

Everything else is portable across the three drivers.

## 12 · File formats

All three Altoria formats carry the same logical document:

```jsonc
{
  "name": "MyPlace",
  "engine_version": "altoria-1.0",
  "instances": [
    { "class": "Part", "name": "Part1",
      "transform": [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1],
      "properties": { "size": "4,1,2", "anchored": "true" } }
  ],
  "assets": [ { "kind": "mesh", "id": "…", "data_b64": "…" } ]
}
```

| Format | Layout | Intended use |
| --- | --- | --- |
| .ATPF | "ATPF" + u32 version + u32 JSON-len + JSON header + binary tail | Whole places / games |
| .ATPM | "ATPM" + u32 version + u32 JSON-len + JSON header | Single model or mesh item |
| .ATXM | `<altoria format="atxm" version="1"><payload>BASE64(JSON)</payload></altoria>` | Human-readable XML envelope |

The binary tail in .ATPF is engine-neutral (column-major float arrays for vertices,
raw bytes for textures) so a Godot importer or a custom Vulkan renderer can consume
the same file.

## 13 · API surface

All API responses are in English. All authenticated routes require
`Authorization: Bearer <token>`.

### RoCRAFTERO AI Assistant

| Method | Path | Purpose |
| --- | --- | --- |
| POST | /ai-assistant-service/chat | Send a message; body { "message", "product_info?" } |
| GET | /ai-assistant-service/info | Returns assistant brand, owner, and system prompt |

### AltoriaPlay — authentication

| Method | Path | Purpose |
| --- | --- | --- |
| POST | /altoriaplay-service/auth/register | Create an account |
| POST | /altoriaplay-service/auth/login | Obtain a bearer token |
| POST | /altoriaplay-service/auth/logout | Revoke the current token |
| GET | /altoriaplay-service/auth/me | Current user's profile |

### AltoriaPlay — users, presence, friends

| Method | Path | Purpose |
| --- | --- | --- |
| GET | /altoriaplay-service/users/{id} | Public profile |
| PATCH | /altoriaplay-service/users/me | Update display name, bio, avatar |
| GET | /altoriaplay-service/users/{id}/inventory | Item inventory |
| PUT | /altoriaplay-service/presence | Set status: 1 = Online, 2 = In Studio, 3 = In Game |
| GET | /altoriaplay-service/presence | Presence list for all users |
| GET | /altoriaplay-service/friends | Friends list |
| POST | /altoriaplay-service/friend-requests | Send a friend request |
| GET | /altoriaplay-service/friend-requests | Pending incoming requests |
| POST | /altoriaplay-service/friend-requests/{id}/accept | Accept |
| POST | /altoriaplay-service/friend-requests/{id}/decline | Decline |

### AltoriaPlay — catalog, codes, economy

| Method | Path | Purpose |
| --- | --- | --- |
| GET | /altoriaplay-service/catalog | Published items |
| GET | /altoriaplay-service/catalog/{id} | Item details |
| POST | /altoriaplay-service/catalog | Create an item (unpublished) |
| POST | /altoriaplay-service/catalog/{id}/publish | Publish an owned item |
| POST | /altoriaplay-service/catalog/{id}/purchase | Buy with Bricks |
| POST | /altoriaplay-service/codes/redeem | Redeem a code for an item |
| GET | /altoriaplay-service/economy/wallet | Bricks balance |
| GET | /altoriaplay-service/economy/transactions | Transaction history |

### AltoriaPlay — games (places)

| Method | Path | Purpose |
| --- | --- | --- |
| GET | /altoriaplay-service/games | Published games |
| POST | /altoriaplay-service/games | Create a game |
| GET | /altoriaplay-service/games/{id} | Game metadata |
| PUT | /altoriaplay-service/games/{id} | Update name/description |
| POST | /altoriaplay-service/games/{id}/publish | Upload a .ATPF (raw body or {"atpf_b64":"…"}) |
| GET | /altoriaplay-service/games/{id}/download | Download the .ATPF |

### AltoriaPlay — forums, groups, chat

| Method | Path | Purpose |
| --- | --- | --- |
| GET | /altoriaplay-service/forums | List forums |
| POST | /altoriaplay-service/forums | Create a forum (admin) |
| GET | /altoriaplay-service/forums/{id}/posts | List posts |
| POST | /altoriaplay-service/forums/{id}/posts | Create a post |
| POST | /altoriaplay-service/posts/{id}/replies | Reply to a post |
| PATCH | /altoriaplay-service/forums/{id}/settings | Update forum settings (admin) |
| GET | /altoriaplay-service/groups | List groups |
| POST | /altoriaplay-service/groups | Create a group |
| GET | /altoriaplay-service/groups/{id} | Group details + members |
| PATCH | /altoriaplay-service/groups/{id}/config | Update config (owner) |
| POST | /altoriaplay-service/groups/{id}/join | Join a group |
| GET | /altoriaplay-service/chats | Chats the user is in |
| POST | /altoriaplay-service/chats/dm | Open a 1:1 chat (friends only) |
| POST | /altoriaplay-service/chats/group | Create a group chat |
| POST | /altoriaplay-service/chats/{id}/invite | Invite a friend to a group chat |
| GET | /altoriaplay-service/chats/{id}/messages | Message history |
| POST | /altoriaplay-service/chats/{id}/messages | Send a message |

### AltoriaPlay — platform admin

| Method | Path | Purpose |
| --- | --- | --- |
| GET | /altoriaplay-service/admin/settings | Read platform_settings (admin) |
| PUT | /altoriaplay-service/admin/settings | Update platform_settings (admin) |
| GET | /altoriaplay-service/admin/admins | List admins (admin) |
| POST | /altoriaplay-service/admin/admins/{id}/grant | Promote a user (admin) |
| POST | /altoriaplay-service/admin/admins/{id}/revoke | Demote a user (admin) |
| GET | /altoriaplay-service/features | Current feature flags (public) |

## 14 · Publishing from the Studio

### Command line

```bash
TOKEN=$(curl -sX POST https://api.rocrafterod.eu.org/altoriaplay-service/auth/login \
  -d '{"username":"alice","password":"hunter22"}' | jq -r .data.token)

GAME_ID=$(curl -sX POST https://api.rocrafterod.eu.org/altoriaplay-service/games \
  -H "Authorization: Bearer $TOKEN" \
  -d '{"name":"MyPlace","description":"First place"}' | jq -r .data.id)

./build/altoria-studio \
    --open myplace.atpf \
    --publish "$GAME_ID" "$TOKEN" \
    --api https://api.rocrafterod.eu.org \
    --headless
```

### In-process API

```cpp
#include "publish/publisher.hpp"

altoria::PublishConfig cfg;
cfg.api_base = "https://api.rocrafterod.eu.org";
cfg.token    = "<bearer token>";
cfg.game_id  = 42;

auto result = altoria::publish_game(cfg, doc);
if (!result.ok) {
    std::fprintf(stderr, "publish failed (%d): %s\n",
                 result.http_status, result.body.c_str());
}
```

## 15 · Troubleshooting

| Symptom | Cause | Fix |
| --- | --- | --- |
| TOKEN_SECRET env var is required | Env var not set | export TOKEN_SECRET=$(openssl rand -hex 32) |
| `Physics backend: Built-in` (expected Jolt) | Jolt Physics was not detected | Check the `find_package(Jolt CONFIG)` output during CMake configuration; add the Jolt installation prefix to `CMAKE_PREFIX_PATH`, then re-run CMake. |
| `Network backend: TCP` (expected ENet) | ENet was not detected | Install `libenet-dev` on Debian/Ubuntu or run `vcpkg install enet:x64-windows` on Windows, then re-run CMake. |
| `listen on <port> failed` | The requested port is already in use or cannot be bound | Choose another port, or stop the process currently using that port. |
| `connect failed` | The server is not running or the host/port is incorrect | Confirm that the server is listening and that the client is using the correct host and port. |
| open store: … no such table | config.json points to a fresh DB | Restart once — migrations run on boot |
| No renderer available. | Neither Vulkan nor GLFW found | Install libvulkan-dev/glfw3, or run with --headless |
| CMake Error: Could not find Vulkan | Vulkan SDK not installed | Install distro package or LunarG SDK, or -DALTORIA_USE_VULKAN=OFF |
| CMake Error: Could not find CURL | libcurl missing | apt install libcurl4-openssl-dev / vcpkg install curl:x64-windows |
| altoria-studio.exe won't start (MinGW) | Missing DLLs | Copy C:\msys64\ucrt64\bin\*.dll next to the exe, or add to PATH |
| invalid .ATPF: not an ATPF file on publish | File isn't a real ATPF | Save via the Studio (--save place.atpf) first |
| insufficient Bricks | Wallet balance below item price | Buy Bricks, or redeem a code |
| authentication required | Missing/expired token | Re-login and pass Authorization: Bearer <token> |
| you can only DM friends | DMs are friends-only by design | Exchange friend requests first |
| the 'chat' feature is disabled on this server | features.chat = false | Enable in config.json and restart |
| runtime admin grants are disabled | admin.allow_runtime_grants = false | Set to true and restart |

## License

Internal RoCRAFTERO Corp project. Not for redistribution outside the company
without written permission.

```text
```

---
