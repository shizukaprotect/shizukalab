<div align="center">

<img src="docs/assets/readme/hero.png" width="100%" alt="ShizukaProtect — a Lua development and analysis toolkit">

**Lua 5.1 · 5.3 · 5.4**  ·  **AES-256-GCM `.lhc` capsule**  ·  **C++17 engine**  ·  **Linux · macOS · Windows · Android**  ·  **MIT**

<img src="https://api.visitorbadge.io/api/visitors?path=shizukaprotect%2Fshizukalab&label=VISITORS&labelColor=%23161a22&countColor=%238b7bff&style=flat-square&labelStyle=upper" alt="Visitors">

</div>

<img src="docs/assets/readme/desk.png" width="100%" alt="01 System diagnostics · 02 Workflow pipeline · Security control matrix">

ShizukaProtect works on standard **Lua 5.1, 5.3 and 5.4**: the `.lua` sources you write and the
`.luac` bytecode that stock `luac` / `lua_dump` produce for those versions. It also has its own `.lhc`
encrypted capsule format. All three interpreters are embedded in one binary (each in its own
namespace), so you pick the target version per operation. Compiled capsules record the version, and
inspection auto-detects it from the bytecode header. It is a clean toolkit for **your own code**:
no game-specific format, no third-party content handling, no proprietary or obfuscated bytecode dialect.

It ships as the `libshizuka` engine, the `shizuka` CLI (Linux / macOS / Windows), an Android app
with a WebView UI, and a small desktop host (`desktop/host.mjs`) that serves the same UI in a browser.

<img src="docs/assets/readme/h-03.png" width="100%" alt="03 The interface">

The UI uses the **"Studio" design language**, a calm, flat, professional workbench. It has slate
surfaces with crisp 1px seams, one confident indigo-violet signal colour with a restrained teal second,
soft shadows and quick, subtle motion. It ships in dark (default) and light ("paper") themes, is fully
keyboard-driven and localized (tr / en / de / es), and needs **no network**.

<img src="docs/assets/readme/lab.png" width="100%" alt="Lua Lab — Solution Explorer, editor, Capsule and Tools cards">

<img src="docs/assets/readme/inspect.png" width="100%" alt="Inspect — function list and decoded listing of a .luac">

<img src="docs/assets/readme/console.png" width="49%" alt="Console — operation log"> <img src="docs/assets/readme/settings.png" width="49%" alt="Settings — project folder, language, theme">

### Demo

<img src="docs/assets/readme/cli-demo.gif" width="100%" alt="The shizuka CLI disassembling a Lua file, sealing it into a password-protected .lhc capsule and decompiling it back">

<sub>Real output of the <code>shizuka</code> CLI: disassemble a script, seal it into an AES-256-GCM <code>.lhc</code> capsule, decompile it back with the right password and get refused with the wrong one.</sub>

<img src="docs/assets/readme/h-04.png" width="100%" alt="04 Highlights">

<img src="docs/assets/readme/highlights.png" width="100%" alt="Compile · Run · Disassemble · Decompile · .lhc capsule · Code protection · IDA-style workspace · Offline">

<img src="docs/assets/readme/h-05.png" width="100%" alt="05 IDE-grade Lab">

A Visual-Studio-style workbench, all local and offline:

- **Editor:** IntelliSense autocomplete, signature help, bracket/quote pairing, breadcrumb status
  bar, symbol outline (`Ctrl+Shift+O`), go to definition (`F12` / Ctrl-click), inline wavy-underline
  diagnostics and a minimap.
- **Workspace:** a **Solution Explorer** tree, a dockable dev panel (`` Ctrl+` ``) with an **Error
  List** (linter findings across all open sources), an **Output** window, and an interactive
  **Console / Immediate** window (sandboxed REPL). Plus **Find all references** (`Shift+F12`),
  **Rename symbol** (`F2`), **Peek definition** (`Alt+F12`), **Find in Files** (with regex), and
  one-click quick fixes.
- **Editor commands:** toggle comment (`Ctrl+/`), move/duplicate/delete/join lines, go to line
  (`Ctrl+G`), snippet insertion, line transforms (**sort / dedupe / case / trim**), a **Task List**
  (`F7`), **bookmarks** (`Ctrl+F2`, `F8`) and a localized shortcut cheat-sheet.
- **Developer tools** (source only): **Format**, **Static analysis**, **Benchmark**, **Bytecode
  diff**, **Minify**, **Code metrics**, **Version compatibility**, **Luau → Lua** and a **String Explorer**, plus
  **workspace export/import**. Only Benchmark executes code, in the Run sandbox.

### Download

Prebuilt `shizuka` CLI binaries for **Linux x64**, **macOS (Apple Silicon)** and **Windows x64**
are attached to every [GitHub Release](https://github.com/shizukaprotect/shizukalab/releases/latest),
with a `SHA256SUMS.txt` to verify them. Unpack and run:

```sh
tar -xzf shizuka-v*-linux-x64.tar.gz && cd shizuka-v*-linux-x64
./shizuka                               # engine status
./shizuka disasm hello.lua              # disassembly listing
./shizuka decompile hello.lhc -p <pw>   # decompile a capsule
```

To build from source instead, see the build steps below.

<a id="build"></a>

<img src="docs/assets/readme/h-06.png" width="100%" alt="06 Build">

Requirements: CMake ≥ 3.18, a C++17 compiler, and zlib development headers.

```sh
./build.sh                 # configures, builds and runs the tests
# or manually:
cmake -S . -B build
cmake --build build -j
```

Outputs: `build/libshizuka.a` and `build/shizuka` (the CLI). The engine CMake also builds under an
Android NDK toolchain (`-DANDROID=…` → `libshizuka.so` with the JNI entry point and 16 KB page
alignment) and under a Termux/clang build on a phone; only the desktop CLI target is gated behind
`NOT ANDROID`.

<img src="docs/assets/readme/h-07.png" width="100%" alt="07 CLI contract">

```
shizuka                           print engine status as JSON
shizuka <op> <name> [optsJson]    run an engine op; file bytes on stdin, JSON result on stdout
shizuka serve                     line-delimited JSON inspection protocol on stdin/stdout
shizuka disasm <file>             print a disassembly listing of a .lua / .luac / .lhc
shizuka decompile <file> [-p PW]  print decompiled Lua source of a .lua / .luac / .lhc
shizuka convert <file> [-l 5.4]   print your Luau source as standard Lua 5.3 (default) or 5.4
```

<img src="docs/assets/readme/h-08.png" width="100%" alt="08 Engine ops">

`shizuka <op> <name> <optsJson>`, with the data on stdin. This is the exact string-in / JSON-out
contract the Android app drives over JNI (`io.shizukaprotect.engine.Engine.call(op, name, data, opts)`).

| op | input `name`/data | effect |
|----|-------------------|--------|
| `status`  | (none) | engine name/version, default Lua version and the full `luaVersions` list |
| `compile` | a `.lua` source | produce a `.lhc` capsule (and a raw `.luac` if `raw:true`) |
| `run`     | a `.lua` source | run in the sandbox; returns `run:{ok,output,returns,steps,stepLimit,memLimit,outputCut}` |
| `repl`    | a `.lua` line (+ `opts.history`) | interactive eval: replays `history` silently then the new line; `repl:{ok,expr,canReplay,output,value,error}` |
| `restore` | a `.lhc` capsule | recover the stored source |
| `extract` | a `.lhc` capsule | recover the raw `.luac` bytecode |
| `info`    | a `.lhc` capsule | read the header; verify integrity if password given |
| `check`   | a `.lua` source | syntax check only |
| `inspect` | source / bytecode / `.lhc` | header + disassembly listing (version auto-detected for bytecode) |
| `format`  | a `.lua` source | re-indent source; returns `formatted` (whitespace-only, re-compiled as a safety net) |
| `lint`    | a `.lua` source | static analysis; `lint:[{line,sev,code,msg}]` (implicit/unknown globals, unused locals, unreachable code, repeated conditions and table keys, `not a == b`, impossible comparisons, bad format strings, loops that never run) |
| `benchmark` | a `.lua` source | time repeated sandboxed runs; `bench:{runs,okRuns,minUs,medianUs,meanUs,p95Us,maxUs,stddevUs,steps}` |
| `diff`    | a `.lua` source + `opts.other` | compile both and diff the disassembly; `diff:{identical,added,removed,lines,truncated}` |
| `minify`  | a `.lua` source | strip comments & non-significant whitespace (token-aware); `minified` (re-compiled as a safety net) |
| `metrics` | a `.lua` source | source counts; `metrics:{lines,code,comment,blank,chars,tokens,functions,maxDepth,decisions,complexity,longestLine,avgLineLen}` |
| `compat`  | a `.lua` source | compile against each embedded Lua version; `compat:{versions:[{v,release,ok,err}],ok,total}` |
| `convert` | a Luau source | port it to standard Lua; `converted`, `notes:[{line,msg}]` and the library functions `added` |
| `strings` | a `.lua` source | extract every string literal (token-aware, comments excluded); `strings:[{line,kind,len,text}]` |

Common options (JSON): `lua` (`"5.1"`/`"5.3"`/`"5.4"`, default `"5.3"`), `password`, `strip`
(default true), `keepSource`, `compress`, `raw`, `bytecode`, `steps`, `indent`/`tabs`,
`runs`/`warmup`, `other`, `history`, `library`. `format`, `lint`, `benchmark`, `diff`, `minify`, `metrics` and
`compat` treat source as **data**. Only `benchmark` executes it (in the Run sandbox); the rest
tokenize or compile without running anything. `minify`, `metrics` and `compat` refuse capsules and
bytecode. Every result is a JSON object with at least `{"name":…, "ok":bool}`.

`convert` works on your own Luau **source**, never on Luau bytecode. It drops types and writes out `+=`,
`continue`, if-expressions and interpolated strings. Luau library functions that Lua lacks, such as
`string.split`, are added as local functions when the file uses them (`--library` / `--no-library` decide
it by hand). Notes mark each line that rests on an assumption. Luau numbers are floats, so `10 / 2`
prints `5.0` in Lua, and `table.freeze` only marks a table. Lua 5.1 is not a target.

The `serve` inspection protocol (one JSON request/reply per line: `open`, `listing`, `disasm`,
`functions`, `strings`, `consts`, `set_const`, `xrefs`, `patch`/`nop`, `comment`, `rename`, `source`,
`compile_save`, `hex`, `save`, …) is documented in
[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md). Renames and comments persist in a per-file sidecar
under `~/.shizukaprotect/`.

<img src="docs/assets/readme/h-09.png" width="100%" alt="09 Code protection">

This tool protects **your own** Lua. Two tiers (plus Off):

- **Obfuscate:** source-level. Debug info is stripped, string literals are encrypted and decoy/opaque
  branches are inserted. Makes casual reading harder. Works on 5.1 / 5.3 / 5.4.
- **Virtualize** (strongest): the compiled bytecode is re-encoded into a per-program custom
  instruction set with randomized opcode numbering, run by a small emitted interpreter, so a standard
  decompiler recovers the *interpreter*, not your logic. Verified equivalent at build time, with a
  safe fallback. Targets 5.3 (falls back to the strongest source tier for 5.1 / 5.4).

> **Read this honestly.** Both tiers raise the *cost* of reverse engineering. **Neither is
> unbreakable, and this project never claims otherwise.** Code that must run on someone else's
> machine without an external secret can always be recovered, because everything needed to run,
> including the keys that decrypt virtualized strings, ships inside the file.
>
> **What actually keeps a secret:** password-encrypt the capsule and keep the password **off the
> device** (a password-protected `.lhc` is AES-256-GCM sealed and the decompiler refuses it), and
> **don't embed high-value secrets as plaintext**. Validate against a stored hash/HMAC and keep
> anything truly sensitive server-side.

<img src="docs/assets/readme/h-10.png" width="100%" alt="10 Documentation">

- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md): components, the `engineCall` facade, the serve
  protocol, the multi-version Lua design, capsule/protection internals.
- [`CONTRIBUTING.md`](CONTRIBUTING.md): building and project guidelines.
- [`SECURITY.md`](SECURITY.md): reporting, cryptography, and the honest threat model.
- [`PRIVACY.md`](PRIVACY.md): what the app collects (nothing) and why it needs no network.
- [`CHANGELOG.md`](CHANGELOG.md): release history.

<img src="docs/assets/readme/h-11.png" width="100%" alt="11 License">

MIT (© shizukaprotect). Bundled Lua 5.1.5 / 5.3.6 / 5.4.8 are © Lua.org / PUC-Rio (MIT); zlib is
© Jean-loup Gailly and Mark Adler. See [`LICENSE`](LICENSE) and
[`LICENSE-3RDPARTY`](LICENSE-3RDPARTY).
