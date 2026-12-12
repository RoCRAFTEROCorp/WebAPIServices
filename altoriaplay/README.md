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
7. [Configuration](#7--configuration)
8. [Storage backends](#8--storage-backends)
9. [File formats](#9--file-formats)
10. [API surface](#10--api-surface)
11. [Publishing from the Studio](#11--publishing-from-the-studio)
12. [Troubleshooting](#12--troubleshooting)

---

## 1 · Repository layout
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

text

---

## 2 · Backend — quick start

Prerequisites: **Go 1.22 or newer**. No C toolchain is required — the SQLite driver
(`modernc.org/sqlite`) is pure Go.

### Linux / macOS

```bash
go mod tidy
TOKEN_SECRET=$(openssl rand -hex 32) go run ./cmd/server
Windows (PowerShell)
powershell
go mod tidy
$env:TOKEN_SECRET = -join ((1..64) | ForEach-Object { '{0:x}' -f (Get-Random -Max 16) })
go run ./cmd/server
The server listens on :8080 by default and logs every request. Health check:

bash
curl -s http://localhost:8080/ai-assistant-service/info | jq
Secrets live in environment variables (TOKEN_SECRET, later AI_API_KEY). Everything
else lives in config.json, which is only used to seed the platform_settings table
on first boot. Admin edits made via /altoriaplay-service/admin/settings persist across
restarts because the seeder uses INSERT OR IGNORE.

3 · Studio Engine — prerequisites
The Studio is a C++20 application. The build is designed so that missing optional
dependencies do not break it — if Vulkan or GLFW is absent, the studio still compiles and
runs in headless mode (useful for CI and scripted publishing).

Dependency	Purpose	Required?
CMake ≥ 3.24	Build system	Yes
C++20 compiler	MSVC 2022 / GCC 12+ / Clang 16+	Yes
libcurl	HTTP publishing to the AltoriaPlay API	Yes
Vulkan loader (+ optional SDK)	Preferred rendering backend	Optional — falls back to OpenGL
OpenGL 4.5 + GLFW 3.3+	Fallback rendering backend	Optional — falls back to headless
Jolt Physics, ENet	Physics + networking (planned)	Not yet wired
4 · Studio Engine — build on Linux
Debian / Ubuntu 22.04+ / Linux Mint / Pop!_OS
bash
sudo apt update
sudo apt install -y build-essential cmake pkg-config git \
    libcurl4-openssl-dev \
    libglfw3-dev libgl1-mesa-dev \
    libvulkan-dev vulkan-tools
libvulkan-dev provides the loader headers. For real GPU rendering you also need your
vendor driver: mesa-vulkan-drivers (AMD/Intel) or nvidia-driver-535+ (NVIDIA).

Fedora 39+ / RHEL 9 / Rocky 9
bash
sudo dnf install -y gcc-c++ cmake make git \
    libcurl-devel \
    glfw-devel mesa-libGL-devel \
    vulkan-loader-devel vulkan-tools
Arch / Manjaro
bash
sudo pacman -S --needed base-devel cmake git \
    curl \
    glfw mesa \
    vulkan-icd-loader vulkan-headers vulkan-tools
Build
bash
cd studio
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DALTORIA_USE_VULKAN=ON \
      -DALTORIA_USE_OPENGL=ON
cmake --build build -j"$(nproc)"
./build/altoria-studio --help
Disable a backend
If a dependency is unavailable, switch it off individually:

bash
# OpenGL only
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DALTORIA_USE_VULKAN=OFF -DALTORIA_USE_OPENGL=ON

# Headless only (no renderer)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
      -DALTORIA_USE_VULKAN=OFF -DALTORIA_USE_OPENGL=OFF
Optional: LunarG Vulkan SDK
To develop against the full Vulkan SDK (validation layers, shaderc, glslc):

Download from https://vulkan.lunarg.com/sdk/home#linux

Source the environment file: source ~/vulkan/1.x.x.x/setup-env.sh

Re-run CMake — it will pick up VULKAN_SDK automatically.

5 · Studio Engine — build on Windows
Two supported toolchains. MSVC + vcpkg is recommended.

A · MSVC 2022 + vcpkg
Install Visual Studio 2022 with the Desktop development with C++ workload.
CMake ships inside VS 2022 — no separate install needed.

Clone and bootstrap vcpkg:

bat
git clone https://github.com/microsoft/vcpkg C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat
Install the native dependencies:

bat
C:\vcpkg\vcpkg install curl:x64-windows glfw3:x64-windows vulkan:x64-windows
vulkan:x64-windows pulls the Vulkan loader and headers. For the full SDK
(validation layers, shaderc) install the LunarG SDK from
https://vulkan.lunarg.com/sdk/home#windows and let it set VULKAN_SDK.

Configure and build from a Developer PowerShell for VS 2022:

powershell
cd studio
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
      -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
      -DCMAKE_BUILD_TYPE=Release `
      -DALTORIA_USE_VULKAN=ON `
      -DALTORIA_USE_OPENGL=ON

cmake --build build --config Release -j
.\build\Release\altoria-studio.exe --help
Publish a place from Windows:

powershell
.\build\Release\altoria-studio.exe `
    --open C:\places\myplace.atpf `
    --publish 1 $env:TOKEN `
    --headless
B · MinGW-w64 + MSYS2 (UCRT64)
Install MSYS2 from https://www.msys2.org/ and open the MSYS2 UCRT64 shell.

Install the toolchain and libraries:

bash
pacman -S --needed \
    mingw-w64-ucrt-x86_64-gcc \
    mingw-w64-ucrt-x86_64-cmake \
    mingw-w64-ucrt-x86_64-make \
    mingw-w64-ucrt-x86_64-pkgconf \
    mingw-w64-ucrt-x86_64-curl \
    mingw-w64-ucrt-x86_64-glfw \
    mingw-w64-ucrt-x86_64-vulkan-loader \
    mingw-w64-ucrt-x86_64-vulkan-headers
Build:

bash
cd studio
cmake -S . -B build -G "MinGW Makefiles" \
      -DCMAKE_BUILD_TYPE=Release \
      -DALTORIA_USE_VULKAN=ON \
      -DALTORIA_USE_OPENGL=ON
cmake --build build -j"$(nproc)"
./build/altoria-studio.exe --help
The produced exe loads libcurl.dll, glfw3.dll, vulkan-1.dll, and
libgcc_s_seh-1.dll from C:\msys64\ucrt64\bin. Either add that folder to PATH
or copy the DLLs next to altoria-studio.exe.

C · Windows — headless only (no Vulkan, no GLFW)
Ideal for CI or for publishing .ATPF files from a build server with no GPU.

powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
      -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
      -DALTORIA_USE_VULKAN=OFF `
      -DALTORIA_USE_OPENGL=OFF

cmake --build build --config Release -j
6 · Verifying the build
Linux / MSYS2
bash
./build/altoria-studio --backend vulkan --new Demo --save demo.atpf
./build/altoria-studio --open demo.atpf --save demo.atpm
Windows (MSVC)
powershell
.\build\Release\altoria-studio.exe --backend opengl --new Demo --save demo.atpf
Expected output on success:

text
Using Vulkan backend.
or

text
Using OpenGL backend.
If you see No renderer available. and you are not using --headless, check that:

the Vulkan loader (vulkan-1.dll / libvulkan.so.1) is on the DLL/so search path;

GLFW is installed and its DLL/so is on the search path;

the GPU driver is up to date.

7 · Configuration
All infrastructure and boot-time defaults live in config.json. There are two
independent top-level sections so the AI assistant and AltoriaPlay can never
leak into each other:

jsonc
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
Precedence (highest wins):

Environment variables — LISTEN, DB_PATH, DB_DRIVER, TOKEN_SECRET, CONFIG_PATH

Values already in the platform_settings DB table (edited via the admin API)

config.json

Hard-coded defaults in internal/config/config.go

Secrets (TOKEN_SECRET, future AI_API_KEY) are only read from env, never from
config.json, so the file can safely be committed to version control.

8 · Storage backends
Default is SQLite (single file, zero setup). To switch to PostgreSQL or MySQL:

Edit config.json:

jsonc
{ "database": { "driver": "postgres", "dsn": "postgres://user:pass@host/db" } }
Import the driver in internal/store/store.go:

go
import _ "github.com/jackc/pgx/v5/stdlib"   // for postgres
// or
import _ "github.com/go-sql-driver/mysql"   // for mysql
Adjust the migrate() DDL for dialect differences — mainly
INTEGER PRIMARY KEY AUTOINCREMENT → BIGSERIAL PRIMARY KEY (Postgres) or
BIGINT AUTO_INCREMENT PRIMARY KEY (MySQL), and INTEGER → BIGINT.

Everything else is portable across the three drivers.

9 · File formats
All three Altoria formats carry the same logical document:

jsonc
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
Format	Layout	Intended use
.ATPF	"ATPF" + u32 version + u32 JSON-len + JSON header + binary tail	Whole places / games (multiple instances + asset buffers)
.ATPM	"ATPM" + u32 version + u32 JSON-len + JSON header	A single model or mesh item for the catalog
.ATXM	<altoria format="atxm" version="1"><payload>BASE64(JSON)</payload></altoria>	Human-readable XML envelope of any of the above
The binary tail in .ATPF is engine-neutral (column-major float arrays for vertices,
raw bytes for textures) so a Godot importer or a custom Vulkan renderer can consume
the same file.

10 · API surface
All API responses are in English. All authenticated routes require
Authorization: Bearer <token>.

RoCRAFTERO AI Assistant
Method	Path	Purpose
POST	/ai-assistant-service/chat	Send a message; body { "message", "product_info?" }
GET	/ai-assistant-service/info	Returns assistant brand, owner, and system prompt
AltoriaPlay — authentication
Method	Path	Purpose
POST	/altoriaplay-service/auth/register	Create an account
POST	/altoriaplay-service/auth/login	Obtain a bearer token
POST	/altoriaplay-service/auth/logout	Revoke the current token
GET	/altoriaplay-service/auth/me	Current user's profile
AltoriaPlay — users, presence, friends
Method	Path	Purpose
GET	/altoriaplay-service/users/{id}	Public profile
PATCH	/altoriaplay-service/users/me	Update display name, bio, avatar
GET	/altoriaplay-service/users/{id}/inventory	Item inventory
PUT	/altoriaplay-service/presence	Set status: 1 = Online, 2 = In Studio, 3 = In Game
GET	/altoriaplay-service/presence	Presence list for all users
GET	/altoriaplay-service/friends	Friends list
POST	/altoriaplay-service/friend-requests	Send a friend request
GET	/altoriaplay-service/friend-requests	Pending incoming requests
POST	/altoriaplay-service/friend-requests/{id}/accept	Accept
POST	/altoriaplay-service/friend-requests/{id}/decline	Decline
AltoriaPlay — catalog, codes, economy
Method	Path	Purpose
GET	/altoriaplay-service/catalog	Published items
GET	/altoriaplay-service/catalog/{id}	Item details
POST	/altoriaplay-service/catalog	Create an item (unpublished)
POST	/altoriaplay-service/catalog/{id}/publish	Publish an owned item
POST	/altoriaplay-service/catalog/{id}/purchase	Buy with Bricks
POST	/altoriaplay-service/codes/redeem	Redeem a code for an item
GET	/altoriaplay-service/economy/wallet	Bricks balance
GET	/altoriaplay-service/economy/transactions	Transaction history
AltoriaPlay — games (places)
Method	Path	Purpose
GET	/altoriaplay-service/games	Published games
POST	/altoriaplay-service/games	Create a game
GET	/altoriaplay-service/games/{id}	Game metadata
PUT	/altoriaplay-service/games/{id}	Update name/description
POST	/altoriaplay-service/games/{id}/publish	Upload a .ATPF (raw body or {"atpf_b64":"…"})
GET	/altoriaplay-service/games/{id}/download	Download the .ATPF
AltoriaPlay — forums, groups, chat
Method	Path	Purpose
GET	/altoriaplay-service/forums	List forums
POST	/altoriaplay-service/forums	Create a forum (admin)
GET	/altoriaplay-service/forums/{id}/posts	List posts
POST	/altoriaplay-service/forums/{id}/posts	Create a post
POST	/altoriaplay-service/posts/{id}/replies	Reply to a post
PATCH	/altoriaplay-service/forums/{id}/settings	Update forum settings (admin)
GET	/altoriaplay-service/groups	List groups
POST	/altoriaplay-service/groups	Create a group
GET	/altoriaplay-service/groups/{id}	Group details + members
PATCH	/altoriaplay-service/groups/{id}/config	Update config (owner)
POST	/altoriaplay-service/groups/{id}/join	Join a group
GET	/altoriaplay-service/chats	Chats the user is in
POST	/altoriaplay-service/chats/dm	Open a 1:1 chat (friends only)
POST	/altoriaplay-service/chats/group	Create a group chat
POST	/altoriaplay-service/chats/{id}/invite	Invite a friend to a group chat
GET	/altoriaplay-service/chats/{id}/messages	Message history
POST	/altoriaplay-service/chats/{id}/messages	Send a message
AltoriaPlay — platform admin
Method	Path	Purpose
GET	/altoriaplay-service/admin/settings	Read platform_settings (admin)
PUT	/altoriaplay-service/admin/settings	Update platform_settings (admin)
11 · Publishing from the Studio
The Studio can publish a .ATPF file straight to AltoriaPlay.

Command line
bash
# 1. Obtain a bearer token
TOKEN=$(curl -sX POST https://api.rocrafterod.eu.org/altoriaplay-service/auth/login \
  -d '{"username":"alice","password":"hunter22"}' | jq -r .data.token)

# 2. Create the game slot and note its id
GAME_ID=$(curl -sX POST https://api.rocrafterod.eu.org/altoriaplay-service/games \
  -H "Authorization: Bearer $TOKEN" \
  -d '{"name":"MyPlace","description":"First place"}' | jq -r .data.id)

# 3. Publish the .ATPF
./build/altoria-studio \
    --open myplace.atpf \
    --publish "$GAME_ID" "$TOKEN" \
    --api https://api.rocrafterod.eu.org \
    --headless
In-process API
The Studio’s publish/publisher.hpp exposes the same call:

cpp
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
12 · Troubleshooting
Symptom	Cause	Fix
TOKEN_SECRET env var is required	Env var not set	export TOKEN_SECRET=$(openssl rand -hex 32)
open store: … no such table	config.json points to a fresh DB	Restart once — migrations run on boot
No renderer available.	Neither Vulkan nor GLFW found	Install libvulkan-dev/glfw3, or run with --headless
CMake Error: Could not find Vulkan	Vulkan SDK not installed	Install distro package or LunarG SDK, or pass -DALTORIA_USE_VULKAN=OFF
CMake Error: Could not find CURL	libcurl missing	apt install libcurl4-openssl-dev / vcpkg install curl:x64-windows
altoria-studio.exe won’t start (Windows MinGW)	Missing DLLs	Copy C:\msys64\ucrt64\bin\*.dll next to the exe, or add to PATH
invalid .ATPF: not an ATPF file on publish	File isn’t a real ATPF	Save via the Studio (--save place.atpf) first
insufficient Bricks	Wallet balance below item price	Buy Bricks, or redeem a code
authentication required	Missing/expired token	Re-login and pass Authorization: Bearer <token>
you can only DM friends	DMs are friends-only by design	Exchange friend requests first
License
Internal RoCRAFTERO Corp project. Not for redistribution outside the company
without written permission.

text

---

### Where to save it

Place it at the repository root:
altoriaplay/
├── README.md ← this file
├── config.json
├── go.mod
├── cmd/
├── internal/
└── studio/

## Admin access (AltoriaPlay only)

Administrator rights are declared in `config.json` under `altoriaplay.admin`.
Nothing here touches the RoCRAFTERO AI Assistant.

```jsonc
"admin": {
  "usernames": ["root", "admin"],
  "user_ids": [],
  "bootstrap_first_user_as_admin": true,
  "sync_on_startup": true,
  "allow_runtime_grants": true
}