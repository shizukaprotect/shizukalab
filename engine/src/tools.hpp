// ShizukaProtect - professional developer tools for the user's own Lua code.
//
// Each tool runs the user's source only as DATA inside a fresh, locked-down Lua state
// (base/string/table/math; no io/os/debug/package), exactly like the obfuscator. None of
// them execute the user's code. All are version-agnostic over source text.
#ifndef SHIZUKA_TOOLS_HPP
#define SHIZUKA_TOOLS_HPP

#include <string>

namespace shz {

// Re-indents Lua source (block depth + brackets), trims trailing whitespace and collapses
// runs of blank lines. It only changes whitespace BETWEEN tokens, never the tokens
// themselves, so semantics are preserved; the caller verifies this by re-tokenizing.
// Returns true and fills `out`; on a tokenizer error returns false with `err` set.
bool formatLua(const std::string& src, int indentWidth, bool useTabs, std::string& out, std::string& err);

// Static analysis of Lua source. Produces a JSON array of findings:
//   [{"line":N,"col":N,"sev":"warn|info","code":"...","msg":"..."}]
// Catches the common real bugs that need no type system: implicit (accidental) globals,
// unused locals, and the mistakes in structure that lint.hpp describes. Returns true with the JSON in `out`
// (possibly "[]"); false with `err` on a tokenizer error.
bool lintLua(const std::string& src, std::string& out, std::string& err);

// Minifies Lua source: drops comments and non-significant whitespace, re-emitting the token
// stream with the minimum spacing needed to keep it lexically identical. Only whitespace is
// removed (no renaming/encryption). The caller re-compiles the result as a safety net.
// Returns true with the minified text in `out`; false with `err` on a tokenizer error.
bool minifyLua(const std::string& src, std::string& out, std::string& err);

// Source-level code metrics (no execution, no bytecode). Produces a JSON object:
//   {"lines","code","comment","blank","chars","tokens","functions","maxDepth",
//    "decisions","complexity","longestLine","avgLineLen"}
// Returns true with the JSON in `out`; false with `err` on a tokenizer error.
bool metricsLua(const std::string& src, std::string& out, std::string& err);

// Extracts every string literal (short and long) with its 1-based line and kind. Produces a
// JSON array: [{"line":N,"kind":"short|long","len":N,"text":"<raw literal, JSON-escaped>"}].
// The source is never executed; literals are returned verbatim (escapes not interpreted).
// Returns true with the JSON in `out` (possibly "[]"); false with `err` on a tokenizer error.
bool stringsLua(const std::string& src, std::string& out, std::string& err);

}  // namespace shz

#endif
