# Changelog

All notable changes to ShizukaProtect are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/), and the project uses semantic versioning.

## [Unreleased]

### Added
- **Luau → Lua** (`convert` op, `shizuka convert <file> [-l 5.4]`, and a button in the Lab). Ports
  your own Luau source to standard Lua 5.3 or 5.4. Type annotations, casts, type declarations and
  attributes are dropped. Compound assignment, `continue`, if-expressions, interpolated strings,
  `const`, loops over a bare table, binary numbers and `_` in numbers are written out in plain Lua.
  Other code, its comments and all line numbers stay as they are, and plain Lua comes out unchanged
  apart from `pairs()` around the value of a loop that names no iterator. The result is compiled
  before it is handed out, and notes list the lines where it rests on an assumption.

  Limits:
  - A table cannot be locked in Lua: the stand-in for `table.freeze` only marks it, and a note says
    so. `table.create(n)` without a value gives an empty table, so `#` may differ once it has holes.
  - Error messages of the stand-ins are worded like Lua's, not like Luau's.
  - `s:split(",")` on a string is pointed out but not rewritten. `math.noise`, `math.sinh`,
    `math.cosh`, `math.tanh`, `debug.info`, `buffer` and `vector` have no stand-in.
  - In Luau every number is a float. Lua 5.3 and 5.4 have integers too, so `10 / 2` prints `5.0`,
    and very large whole numbers wrap around.
  - A loop over a bare value is taken to walk a table. `__iter` is not supported, and an iterator
    function kept in a variable needs its `pairs()` removed; the notes point at these loops.
  - `a.b.c += 1` reads `a.b` twice, which shows only if a metamethod has side effects.
  - Comments inside a dropped type go with it.
  - `class`, `if local`, `while local` and exported values are refused with an error, and Lua 5.1
    is not a target because it has no `goto`.

- **Library stand-ins for converted code.** Lua lacks some general-purpose Luau functions. Those the
  source uses are now added as local functions on the line of its first statement: `table.create`,
  `find`, `clone`, `clear`, `freeze`, `isfrozen`, `getn`, `maxn`, `foreach`, `foreachi`;
  `string.split`; `math.clamp`, `sign`, `round`, `lerp`, `map`, `isnan`, `isinf`, `isfinite`, `pow`,
  `log10`, `atan2`, `ldexp`, `frexp` and the constants; all of `bit32`; `unpack` and `typeof`. No line
  moves, no global changes, and a name that the source defines itself is left alone. This happens for
  `.luau` files and for source with Luau syntax. Plain Lua stays as it is, with a note on what is
  missing. `--library` / `--no-library`, the `library` option of the op, or the button in the Lab
  dialog force it on or off. The op reports the names in `added` and `held`.
- **Thirteen more checks in static analysis** (`lint` op and the Lab), for code that parses as Lua 5.1
  to 5.4: `unreachable-code`, `duplicate-condition`, `identical-operands`, `not-precedence`
  (`not a == b`), `and-or-falsy` (`a and nil or b`), `duplicate-key`, `redeclared-local`,
  `duplicate-param`, `type-mismatch` (`#t == nil`, `x == {}`), `unknown-type-name`
  (`type(x) == "int"`), `format-string`, `loop-range` (`for i = #t, 1 do`) and `missing-value`
  (`local a, b = 1`). The existing codes and the shape of a finding are unchanged.

### Fixed
- **Decompiler: far more structured code.** One label in the wrong block used to turn a whole file into
  gotos over registers. Labels now go to the block where every `goto` sees them, and if a function
  still cannot be structured, only that function falls back. In 351 Lua files of a TeX distribution,
  43 of about 3,700 functions fall back instead of 1,615, and 381 instead of 1,531 without debug
  information.
- **Decompiler: multiple assignment.** `a, t.x = f()` and `a, b = ...` come out as written; they used to
  make the function fall back.
- **Decompiler: wrong code.** Some output compiled but did something else: a `repeat` without a body lost
  part of its condition, `if a or b then do local ... end end` could skip its body, an `until` could read
  a local of a block inside the loop, and calls or variables that a call changes could be
  evaluated in another order. Where the order cannot be kept, the function falls back.
- **False alarms in static analysis.** `self.x = v` in a method was reported as an assignment to a
  global `self`, and a local that only the `until` condition of its loop reads as unused. An
  assignment to a field, `a.b = 1`, no longer counts as creating the global `a`: that is now reported
  as a reference to an undefined global, unless the file or Lua defines it.
- Static analysis no longer reports the label of a `goto` as an unknown global.
- **Strings that span lines** (`"\z"` or a backslash at the end of a line). `format`, `minify`, `lint`,
  `metrics` and `strings` declined such files with `unterminated string`, or counted the lines after
  the string wrongly. A file that ends its lines with CR alone is now read correctly too, and a
  backslash before a CRLF line break no longer turns the obfuscation of the file off.
- `format` no longer changes what is inside a string or comment that spans lines: it removed blanks
  at the ends of lines and merged blank lines there. Code after `]])` keeps its indentation.
- `minify` no longer refuses `t[ [[x]] ]` and `1. and x`.
- `lint` no longer fails on a loop with a function in its header.

## [1.10.1] — 2026-12-20

### Fixed
- **CLI:** running `shizuka` with no arguments crashed with
  `basic_string: construction from null` instead of printing the engine status JSON.

### Added
- **Prebuilt CLI downloads.** Every `v*` tag now builds the `shizuka` CLI for Linux, macOS and
  Windows in GitHub Actions and attaches the archives to a GitHub Release.

## [1.10.0] — 2026-12-18

### Changed
- **App logo redrawn for the Studio interface.** The header crest is now a flat, geometric
  indigo-violet shield carrying the `[ ]` code-bracket mark with a teal core — theme-aware via
  `currentColor`/`var(--accent)` — replacing the old brass/metallic skeuomorphic emblem.
- **New app/favicon icon** (`icon.svg`) in the Studio palette: dark slate rounded square, violet
  brackets, teal gem — consistent with the in-app logo and both themes.
- Updated the browser `theme-color` to the Studio canvas (`#0c0e13`).

## [1.9.0] — 2026-12-18

### Changed
- **Brand-new interface — the "Studio" design language.** The whole UI was redrawn from
  scratch around a calm, professional workbench aesthetic: flat slate surfaces with crisp 1px
  seams, generous rhythm, one confident indigo-violet signal colour with a restrained teal
  second, soft shadows and quick, subtle motion.
  - Retired the old 3D "command deck" (curved brass arc header, perspective page-swings, neon
    circuit-grid table, skeuomorphic keycaps) in favour of a flat top bar, flat nav and quiet
    page transitions.
  - Rewrote the token system (`tokens.css`) — palette, type scale, spacing, radii, shadows and
    motion — and added a `studio.css` presentation layer; behaviour and every JS contract are
    unchanged. Both the dark (default) and light ("paper") themes were re-tuned.
  - Recoloured the editor console to the Studio palette (violet keywords, teal members, amber
    numbers, green strings) on a slate surface.

## [1.8.0] — 2026-12-18

### Added
- **New engine op `strings`** — extracts every string literal (short and long) from a source,
  token-aware so matches inside comments are never counted, returning each literal's line, kind
  and byte length. Runs the source only as data in the locked-down tool sandbox.
- **String Explorer** in the Lab Tools card and command palette — lists every literal with a
  live filter box; each row jumps to its line. Useful for audits, i18n and string hunting.
- **Workspace export / import** — save every open source document to a single
  `shizuka-workspace.json` and reload the whole set later (command palette), for backups and
  moving work between devices.

## [1.7.0] — 2026-12-18

### Added
- **Line transforms** (VS *Edit → Advanced* style) in the command palette: **sort lines** (A→Z / Z→A),
  **remove duplicate lines**, **UPPERCASE / lowercase** the selection, **trim trailing whitespace**,
  and **join lines** (`Ctrl+Shift+J`).
- **Task List** (`F7`) — scans the active document for `TODO`, `FIXME`, `HACK`, `XXX`, `BUG` and
  `NOTE` comment markers and lists them with colour-coded tags; each row jumps to the line.
- **Bookmarks** — toggle on the caret line (`Ctrl+F2`) with a gutter dot, jump between them
  (`F8` / `Shift+F8`), and a **bookmark list** modal (with *Clear all*).
- **Keyboard-shortcuts cheat-sheet** — a command-palette entry that opens a full, localized
  reference of every editor and Lab shortcut.

## [1.6.0] — 2026-12-18

### Added
- **Editor line-editing commands**, matching a full IDE:
  - **Toggle line comment** (`Ctrl+/`) across the selection.
  - **Move lines up/down** (`Alt+↑` / `Alt+↓`) and **duplicate lines** (`Shift+Alt+↑` / `Shift+Alt+↓`).
  - **Delete line** (`Ctrl+Shift+K`).
  - **Go to line** (`Ctrl+G`) with a validated prompt.
- **Find in Files** — a fourth dock tab that searches across *every* open source document,
  with match-case and regular-expression toggles, results grouped by file (each row jumps to
  the line), and **Replace all** across documents.
- **Error List quick fixes** — rows for implicit globals and unused locals now carry a one-click
  fix (add `local`, or comment the line) that re-lints afterward.
- **Snippet insertion** — a toolbar button and `Ctrl`-palette command insert common Lua
  templates (function, if/else, numeric & generic `for`, `while`, `repeat`, `pcall`, module, class).

## [1.5.0] — 2026-12-18

### Added
- **Visual-Studio-style developer workspace in the Lab**, all local, no network:
  - **Solution Explorer.** The document sidebar is now a tree grouped by kind (source / bytecode /
    capsule) with per-group counts, and a right-click context menu (open, rename, close, new).
  - **Developer dock** (toggle from the editor toolbar or `Ctrl+``) with three docked tabs:
    - **Error List** — aggregates the linter across *every* open source document, with a live
      count badge; each row jumps to the offending file and line.
    - **Output** — a running log of every operation and of captured `run()` output, timestamped.
    - **Console (Immediate window)** — an interactive Lua REPL running in the same isolated
      sandbox as Run. Lines accumulate so earlier `local`s stay in scope; expressions print their
      value (the standard `return <expr>` trick), statements are remembered for replay, and history
      `print` output is suppressed so only the new line's output shows. `↑`/`↓` walk input history;
      `.load` imports the current script (its globals become callable), `.clear`, `.reset`, `.help`.
      Backed by a new sandboxed `repl` engine op.
  - **Refactoring.** **Find all references** (`Shift+F12`), **Rename symbol** (`F2`, with a name
    check and a replace-count preview) and **Peek definition** (`Alt+F12`) — all token-accurate
    (strings, comments and numbers are skipped) and operating on the current buffer.
  - New command-palette entries and keyboard shortcuts for every item above.
  - Localized for Turkish, English, German and Spanish.

### Changed
- Version bumped to 1.5.0 (`versionCode` 10500).

### Notes
- The console evaluates only your own source as data in a locked-down interpreter (no `io`/`os`/
  `require`); it is a development aid, not a way to run host programs. Rename is a buffer-wide
  identifier replacement, so review a rename of a very common name before saving.

## [1.4.0] — 2026-12-17

### Added
- **Three more developer tools in the Lab**, all source-only and running locally with no network.
  Each has a Tools-card button, a command-palette entry and its own result view, and refuses
  capsules/bytecode:
  - **Minify** (`minify` op). Strips comments and non-significant whitespace with a token-aware
    pass that inserts a space only where two tokens would otherwise merge, then re-compiles the
    result as a safety net and leaves the source unchanged if the minified form would not compile.
    The result view reports the byte size before/after and the percentage saved, and offers
    **Copy** or **Apply to editor** (it never overwrites the buffer silently).
  - **Code metrics** (`metrics` op). Source-level counts with no execution: total/code/comment/blank
    lines, functions, cyclomatic complexity, maximum nesting depth, tokens, characters, longest
    line and average line length.
  - **Version compatibility** (`compat` op). Compiles the source against every embedded Lua version
    (5.1, 5.3, 5.4) and reports, per version, whether the syntax is accepted and the first error if
    not.
- Localized for Turkish, English, German and Spanish.

### Changed
- Version bumped to 1.4.0 (`versionCode` 10400).

## [1.3.0] — 2026-12-17

### Added
- **IDE-grade code editor.** The Lab editor gains a broad, Visual-Studio-style feature set, all
  running locally with no network:
  - **IntelliSense autocomplete** (as-you-type or Ctrl+Space): Lua keywords, standard-library
    members (`string`/`table`/`math`/`os`/`io`/`coroutine`/`utf8`) and the symbols declared in the
    buffer, each with a type icon and a signature detail. Member completion after `.`/`:`.
  - **Signature help** tooltip while the caret is inside a known function call.
  - **Bracket & quote pairing**: auto-close, type-over, backspace-deletes-pair, selection wrapping,
    and an Enter that splits an open/close pair onto three indented lines.
  - **Status bar**: line/column, selection size, the enclosing function (breadcrumb) and the active
    Lua version.
  - **Symbol outline / Go to symbol** (Ctrl+Shift+O, toolbar button, command palette) and
    **Go to definition** (F12 or Ctrl/Alt+click).
  - **Inline diagnostics**: static-analysis findings show as wavy underlines (amber for warnings,
    cyan for info) with matching gutter markers; they clear as you edit.
  - **Minimap**: a zoomed-out code overview with a draggable viewport, on by default on wide
    screens and toggled from the status bar.
  - Localized for Turkish, English, German and Spanish.

### Changed
- Version bumped to 1.3.0 (`versionCode` 10300).

### Notes
- Code folding is intentionally not implemented: the lightweight textarea-based editor cannot hide
  line ranges without faking it, so it is left out rather than shipped broken.

## [1.2.0] — 2026-12-17

### Added
- **Developer tools in the Lab.** Four source-only tools that analyse or measure your own code
  without changing its behaviour, each with its own view and command-palette entry:
  - **Formatter** (`format` op). Re-indents Lua by block depth using a safe retokenise-and-reprint
    pass: only whitespace between tokens changes, strings and comments are left byte-for-byte, and
    the result is re-compiled as a safety net — if it would not compile, the original is kept. The
    pass is idempotent.
  - **Static analysis / linter** (`lint` op). Flags implicit globals (assignment without `local`),
    unknown globals, and unused locals, with line numbers and severities. Clean code reports
    nothing; findings are clickable and jump to the line.
  - **Benchmark** (`benchmark` op). Times repeated sandboxed runs (with warm-up) and reports a
    distribution — median, mean, fastest, slowest, 95th percentile and standard deviation — using
    the same locked-down interpreter as Run.
  - **Bytecode diff** (`diff` op). Compiles two sources to bytecode, normalises volatile addresses,
    and shows a line-by-line disassembly diff with an identical/added/removed summary.
- All four run user code only as **data** (format and lint never execute it; benchmark and diff use
  the same sandbox as Run — base/string/table/math only, no `io`/`os`/`require`, with instruction
  and memory limits). They are available on source documents in the Lab **Tools** card and via the
  command palette, localized for Turkish, English, German and Spanish.

### Changed
- Version bumped to 1.2.0 (`versionCode` 10200).

## [1.1.0] — 2026-12-15

### Added
- **Multi-version Lua support.** Lua 5.1.5 and 5.4.8 are embedded alongside 5.3.6 (each in its own
  C++ namespace). `compile`, `check`, `inspect`/disassemble and the new `run` op work on all three;
  the target version is chosen in the Lab terminal title bar or via `opts.lua`, capsules record the
  version, and inspection auto-detects it from the bytecode header.
- **Sandboxed Run.** A new `run` engine op executes source in a locked-down Lua state
  (base/string/table/math/coroutine/utf8 only, no `io`/`os`/`require`, text-only `load`, with
  instruction and memory limits) and returns captured `print` output and return values. The Lab
  terminal gains a **Run** button with an output/return-values view. Bytecode is never executed.
- **Version-aware obfuscation.** Obfuscate now works on Lua 5.1 as well as 5.3/5.4: for a 5.1
  target the engine emits pure-arithmetic equivalents (5.1 has no integer bitwise operators) and
  avoids 5.1's ambiguous-call-across-newline rule, so hardened source still compiles and runs
  identically.
- **Editor: find & replace.** Ctrl/Cmd+F (find) and Ctrl/Cmd+H (replace) in the Lab editor, with
  match count, next/previous, replace and replace-all.
- **Editor: live syntax checking.** The editor runs a background syntax check when typing settles
  and marks the offending line, clearing it once the code is valid.
- **Tests & CI.** The test suite and fuzzer are back in the repository (and excluded from release
  zips via `.gitattributes`), now covering the multi-version backends and version-aware
  obfuscation. GitHub Actions build and test the engine on Linux and macOS, lint the UI scripts,
  and build an unsigned release APK on version tags.
- **Project docs.** Added `PRIVACY.md`, `SECURITY.md`, `CONTRIBUTING.md`, this changelog and
  `docs/ARCHITECTURE.md`.

### Changed
- `status` now reports the full list of supported Lua versions (`luaVersions`).
- The VM virtualize tier continues to target Lua 5.3; selecting it for 5.1/5.4 falls back to the
  strongest source tier and says so in the result message.
- Version bumped to 1.1.0 (`versionName` 1.1.0, `versionCode` 10100; engine app version 1.1.0).
- README updated for multi-version support and the `run` op.

## [1.0.0] — 2026-12-14

### Added
- Initial release: `libshizuka` engine, `shizuka` CLI, Android app with a WebView UI, and the
  desktop UI host.
- Compile Lua 5.3 source to bytecode and to the AES-256-GCM `.lhc` capsule format (PBKDF2-SHA256,
  optional password, optional zlib compression).
- Disassembly, a structured decompiler (with verification), and an IDA-style inspection workspace
  over a line-delimited JSON protocol.
- Code protection tiers (Obfuscate, Virtualize) with build-time equivalence verification and safe
  fallback, documented honestly as deterrents with explicit limits.
