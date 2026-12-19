# Architecture

ShizukaProtect is one C++ engine with several front ends. The engine does all the work; the CLI,
the Android app and the desktop host are thin shells over the same two interfaces.

```
                         ┌───────────────────────────┐
  Android app  ─JNI────▶ │                           │
  shizuka CLI  ─argv───▶ │   libshizuka  (C++17)     │ ◀── embedded Lua 5.1.5 / 5.3.6 / 5.4.8
  desktop host ─stdio──▶ │                           │ ◀── zlib
  (WebView UI) ─HTTP──▶  └───────────────────────────┘
```

Two namespaces, deliberately separate:

- **`shz`** — the core engine. `Bytes = std::string`. Crypto, the capsule format, the JSON
  facade, the multi-version Lua backends, the obfuscator and the virtualizer.
- **`shzx`** — the inspector / decompiler. `Bytes = std::vector<uint8_t>`. The chunk model,
  disassembly listing, the structured decompiler and the inspection workspace.

## Two interfaces

### 1. The `engineCall` facade (stateless, string-in / JSON-out)

```cpp
std::string shz::engineCall(op, name, data, optsJson);
```

Every call is independent: `op` is the verb, `name` is a display/file name, `data` is the file
bytes, `optsJson` is a flat JSON object of options, and the result is a JSON object. This is exactly
what the Android app calls over JNI and what the CLI and desktop host forward. Ops:
`status`, `compile`, `run`, `restore`, `extract`, `info`, `check`, `inspect`. See the README for
the per-op table and option list.

Exceptions never cross the JNI boundary — `engineCall` wraps everything and returns an error
object instead.

### 2. The serve protocol (stateful inspection session)

`shizuka serve` is a persistent process speaking one JSON request/reply per line. It holds an open
chunk and supports listing, decompilation, cross-references, constant edits, patch/assemble,
renames and comments (persisted to a per-file sidecar), hex view and save. This is what drives the
IDA-style workspace. (The inspector targets Lua 5.3.)

## Multi-version Lua

Three interpreters live in one binary without symbol clashes:

- **Lua 5.3.6** is built as the `lua53` static library and linked normally (it is also the version
  the decompiler and virtualizer target).
- **Lua 5.1.5** and **Lua 5.4.8** are compiled *inside* C++ namespaces (`shz::ml::l51`,
  `shz::ml::l54`) by `ml51.cpp` / `ml54.cpp`, which `#include` the upstream `.c` files directly, so
  their globals never collide with 5.3 or each other. `ml_common.inc` / `ml_list.inc` hold the
  shared, version-agnostic logic.

They are reached only through a small function table:

```cpp
struct shz::ml::Backend {
  const char* version;   // "5.1" / "5.3" / "5.4"
  const char* release;   // "Lua 5.1.5", ...
  unsigned char header;  // bytecode header version byte: 0x51 / 0x53 / 0x54
  bool (*compile)(...);  bool (*check)(...);  bool (*list)(...);  RunResult (*run)(...);
};
```

`backend("5.1")` resolves a version string; `backendForBytecode(bc)` resolves one from a chunk's
header byte (how `inspect`/`extract` auto-detect the version). `engineCall` picks the backend from
`opts.lua` for source operations.

The **run sandbox** opens only `base`, `string`, `table`, `math`, `coroutine` (and `utf8` on 5.3+),
removes `io`/`os`/`require`/`dofile`/`loadfile`, forces text-only `load`, captures `print`, and
enforces instruction (count-hook) and memory (allocator) limits.

## The `.lhc` capsule

`capsule.cpp` packs the source and/or bytecode into a single file:

- Header with tool/version, Lua version, cipher, flags, sizes, timestamp and a source hash.
- Payload optionally zlib-compressed, then sealed with **AES-256-GCM**. With a password the key is
  derived by **PBKDF2-HMAC-SHA256** (600k iterations); without one, a fixed public key gives
  integrity only. The header is always rebuilt from parsed fields on read (never trusted verbatim).

Crypto primitives (`crypto.cpp`) are self-contained and verified against known-answer vectors in
the test suite.

## Code protection

- **Obfuscate** (`obfuscate.cpp`) is a source→source transform authored in Lua and run inside a
  locked-down 5.3 state: it strips names, encrypts string literals, and inserts opaque-false decoy
  branches. It is version-aware — for a 5.1 target it emits pure-arithmetic equivalents. Output is
  self-checked (it must compile) with a safe fallback to the original.
- **Virtualize** (`virtualize.cpp`) re-encodes compiled 5.3 bytecode into a per-program custom
  instruction set executed by a small emitted interpreter, so a standard decompiler recovers the
  interpreter rather than the logic. The result is verified to run identically to the original at
  build time; on any failure the engine falls back to the strongest source tier.

Both are deterrents with explicit limits — see the README and `SECURITY.md`.

## Front ends

- **CLI** (`cli/main.cpp`): maps subcommands to `engineCall` / `serve`.
- **Desktop host** (`desktop/host.mjs`): a localhost-only HTTP server that serves the WebView UI
  and forwards `lua`/`ida`/`fs` calls to the engine binary. CSRF/rebinding-protected.
- **Android** (`android/`): a single-activity app hosting the same UI in a WebView, bridged to the
  engine through `engine/src/jni.cpp` (`libshizuka.so`). The UI (`app/src/main/assets/ui`) is plain
  HTML/CSS/JS with no build step and no runtime network use.

## Tests & CI

`tests/tests.cpp` covers crypto vectors, the capsule, JSON, the engine facade, the decompiler
(including a corpus round-trip), inspection, loader hardening, obfuscation, virtualization and the
multi-version backends; `tests/fuzz.cpp` fuzzes the decompiler. They build with
`-DSHIZUKA_TESTS=ON` and are kept in the repo but excluded from release zips (`.gitattributes`).
GitHub Actions run the engine build+tests on Linux and macOS and lint the UI scripts.
