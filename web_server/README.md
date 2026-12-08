# SCID Web UI (`scid-web`)

An optional, additive **native C++20 HTTP/SSE server** (`web_server/`) and **React + TypeScript + Chessground workbench** (`web/`) built directly on SCID's Tcl-free C++ core (`scidBaseT`, `SortCache`, `SearchIndex`, `PBook`, `polyglot`).

It leaves the classic Tcl/Tk `scid` binary completely untouched and is opt-in via `-DBUILD_WEB_UI=ON`.

---

## Features (v1 — Read-Only Workbench)

- **Native SCID Database Engine:** Opens SCID5 (`.si5`), SCID4 (`.si4`), and PGN databases directly in C++ (`FMODE_ReadOnly`) — fast startup and sub-second Opening Tree queries even on 13M+ game mega-databases.
- **Virtualized Game List:** Sortable, filterable game list supporting 10M+ games via windowed `@tanstack/react-virtual` pagination.
- **Header Search & Position Filtering:** Full SCID header search (`search_index`) plus Opening Tree position filtering.
- **Opening Tree & Polyglot `.bin` Books:** Live W/D/L bars, average/performance Elo, ECO classification (`scid.eco`), and Polyglot opening book browser.
- **Streaming UCI Engine Analysis:** Server-Sent Events (SSE) MultiPV analysis with evaluation bar, best-move & tree-move arrows, and multi-move PV click-through.
- **Interactive Board & Notation:** Chessground board with pawn promotion picker, Paste FEN / Paste PGN loader, local move exploration, comments/NAGs/variations, and FEN/PGN copy.
- **Resizable & Relocatable Panes:** Drag any pane border to resize, drag `⋮⋮` pane headers to split or swap panes, choose built-in layout presets, with persistence in `localStorage`.

---

## Requirements

- **Backend (`scid-web`):** Linux/macOS (POSIX; `uci_manager` uses POSIX pipes/`fork`/`poll`), CMake ≥ 3.15, C++20 compiler. Uses system `cpp-httplib` and `nlohmann_json` via `find_package()` when installed, falling back to CMake `FetchContent`.
- **Frontend (`web/`):** Node.js ≥ 20 and `npm` (only needed to build the static bundle; `scid-web` serves the prebuilt `web/dist/` directory with zero Node runtime at deploy time).

---

## Building

### 1. Build the C++20 server (and optional GoogleTest suite)

```bash
cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release -DBUILD_WEB_UI=ON -DGTEST=ON
cmake --build build-web --target scid-web scid_web_tests -j
./build-web/scid_web_tests
```

### 2. Build the React static bundle

```bash
cd web
npm ci
npm run build
```

---

## Running `scid-web`

```bash
./build-web/scid-web \
  --host 127.0.0.1 \
  --port 8780 \
  --db-dir /path/to/scid/databases \
  --book-dir /path/to/scid/books \
  --eco-file ./scid.eco \
  --engines-config /path/to/engines.json \
  --static-dir ./web/dist \
  --autoload "my_games,reference/bigbase"
```

### CLI Options

| Flag | Default | Description |
|---|---|---|
| `--host <addr>` | `127.0.0.1` | Bind address (keep loopback behind a reverse proxy / Tailscale Serve) |
| `--port <port>` | `8780` | HTTP listen port |
| `--db-dir <dir>` | `.` | Root directory scanned for `.si5`, `.si4`, and `.pgn` databases (repeatable) |
| `--book-dir <dir>` | *(none)* | Root directory scanned for Polyglot `.bin` books (repeatable) |
| `--eco-file <path>` | *(none)* | Path to `scid.eco` for ECO code & opening name classification |
| `--engines-config <path>` | *(none)* | JSON file declaring available UCI engines (see below) |
| `--static-dir <dir>` | *(none)* | Directory containing the built `web/dist/` static assets |
| `--autoload <ids>` | *(none)* | Comma-separated relative catalog IDs to open at startup |
| `--tree-cache <n>` | `1000` | `TreeCache` position slots per open database |

### `engines.json` Format

```json
{
  "engines": [
    {
      "id": "stockfish",
      "name": "Stockfish 19",
      "command": "/usr/bin/stockfish",
      "args": [],
      "options": {
        "Threads": 6,
        "Hash": 1024
      }
    }
  ]
}
```

---

## Security & Safety Model

- **Read-only by design:** All databases are opened with `FMODE_ReadOnly`, so `scid-web` will never modify or corrupt live `.si5` files.
- **Canonical path allowlisting:** Database and book catalog lookups reject path traversal (`..` or paths outside configured `--db-dir` / `--book-dir`).
- **Loopback default:** Binds to `127.0.0.1` by default with no built-in authentication. For remote/LAN/tablet access, front it with an authenticated reverse proxy or private mesh VPN (e.g. Tailscale Serve).
