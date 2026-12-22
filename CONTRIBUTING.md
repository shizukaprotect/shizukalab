# Contributing to ShizukaProtect

Thanks for your interest. ShizukaProtect is a toolkit for working with **your own** Lua code; it is
deliberately scoped to development and analysis, with code protection presented honestly as a
deterrent (never as "uncrackable"). Contributions that keep that scope and that honesty are
welcome.

## Building

Requirements: CMake ≥ 3.18, a C++17 compiler, and zlib development headers.

```bash
./build.sh                 # builds libshizuka + the shizuka CLI into ./build
```

`-DSHIZUKA_TESTS=ON` builds the test suite and fuzzer when a `tests/` folder is present. That
folder is not published in this repository yet, so the public checks are the smoke test and UI
check below.

The desktop UI host (Node 18+):

```bash
node desktop/host.mjs --engine ./build/shizuka --home ~/shizuka-lab --port 7791
# then open http://127.0.0.1:7791
```

The Android app lives under `android/` (Gradle). `android/build-on-phone.sh` builds an APK
on-device with the NDK; the release workflow does not build it.

## Running the checks before a PR

- `./build/shizuka` prints its status JSON, and `printf 'print("ok")\n' | ./build/shizuka check smoke`
  succeeds: the same smoke test CI runs.
- `node --check` on `android/app/src/main/assets/ui/js/*.js` and `desktop/*.mjs`: UI scripts must
  parse.
- If you touch the UI, sanity-check it in the desktop host at both desktop and phone widths; there
  must be no horizontal overflow and no console errors.

CI (`.github/workflows/release.yml`) builds the CLI on Linux, macOS and Windows, runs the smoke
test, and checks that the UI scripts parse, on every push and pull request. `secrets.yml` scans
the repository and its history with hushhound.

## Code layout

In short:

- `engine/src/` — the C++ engine. Core (namespace `shz`): crypto, capsule, JSON, the `engineCall`
  facade, the multi-version Lua backends (`multilua.*`, `ml51/ml53/ml54.cpp`), obfuscator and
  virtualizer. Inspector/decompiler (namespace `shzx`): chunk model, listing, decompiler, workspace.
- `cli/` — the `shizuka` command-line front end.
- `desktop/` — the localhost UI host.
- `android/` — the Android app and WebView UI (`app/src/main/assets/ui`).

## Guidelines

- **Keep the scope.** This is a tool for your own code. No game-specific formats, no third-party
  content handling, nothing designed to bypass another system's protections.
- **Be honest about protection.** Don't add claims like "unbreakable" or invented metrics. Keep the
  README's "limits" framing intact.
- **No secrets, no destructive behavior.** Anti-tamper may refuse to run; it must never retaliate,
  damage data, or touch the OS, files or network.
- **Match the existing style.** C++17, small focused functions, no new third-party runtime
  dependencies beyond zlib and the bundled Lua. Comments explain *why*.
- **Add a test** for engine/behavior changes, and keep every version (5.1/5.3/5.4) working.

## Commits and PRs

Keep commits focused and messages descriptive (what changed and why). Open a PR against the default
branch; describe the change, how you tested it, and any user-visible effect. By contributing you
agree your contributions are licensed under the project's MIT license.

Everyone taking part is expected to follow the [Code of Conduct](CODE_OF_CONDUCT.md).
