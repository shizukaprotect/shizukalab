cmake_minimum_required(VERSION 3.18)
project(shizukaprotect C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(SHIZUKA_TESTS "Build ShizukaProtect tests and fuzzer" OFF)

# --- Lua 5.3.6 (MIT, (c) Lua.org / PUC-Rio) ------------------------------------------------------
# Lua 5.1.5 and 5.4.8 (engine/third_party/lua51, lua54) are not built here: ml51.cpp / ml54.cpp
# include their sources directly so each version lives in its own namespace.
file(GLOB LUA_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/engine/third_party/lua53/*.c)
add_library(lua53 STATIC ${LUA_SOURCES})
target_include_directories(lua53 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/engine/third_party/lua53)
set_target_properties(lua53 PROPERTIES C_STANDARD 99)
if(UNIX AND NOT ANDROID)
  target_compile_definitions(lua53 PRIVATE LUA_USE_POSIX)
endif()

# --- zlib (permissive) ---------------------------------------------------------------------------
find_package(ZLIB REQUIRED)

# --- libshizuka: one clean engine (capsule/crypto/compile/disasm + decompiler + inspect-serve) ---
add_library(shizuka STATIC
  # core (namespace shz, Bytes = std::string)
  engine/src/crypto.cpp
  engine/src/json.cpp
  engine/src/capsule.cpp
  engine/src/lualist.c
  engine/src/obfuscate.cpp
  engine/src/tools.cpp
  engine/src/luau.cpp
  engine/src/luau_library.cpp
  engine/src/lint.cpp
  engine/src/virtualize.cpp
  engine/src/engine.cpp
  # multi-version Lua: 5.1 and 5.4 are compiled inside their own namespaces next to 5.3
  engine/src/multilua.cpp
  engine/src/ml51.cpp
  engine/src/ml53.cpp
  engine/src/ml54.cpp
  # inspector / decompiler (namespace shzx, Bytes = std::vector<uint8_t>)
  engine/src/strutil.cpp
  engine/src/jsonx.cpp
  engine/src/console.cpp
  engine/src/fsutil.cpp
  engine/src/hashutil.cpp
  engine/src/app.cpp
  engine/src/lua_format.cpp
  engine/src/lua_chunk.cpp
  engine/src/lua_view.cpp
  engine/src/lua_decompile.cpp
  engine/src/inspect_server.cpp)
target_include_directories(shizuka PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/engine/src)
target_compile_definitions(shizuka PRIVATE SHIZUKA_EMBED_LUA)
target_link_libraries(shizuka PUBLIC lua53 ZLIB::ZLIB)
if(NOT MSVC)
  target_compile_options(shizuka PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra>)
endif()
# the vendored Lua 5.1 / 5.4 sources are compiled as-is: their warnings are upstream's
set_source_files_properties(engine/src/ml51.cpp engine/src/ml54.cpp PROPERTIES COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>")

# --- CLI: shizuka / shizuka_cli ------------------------------------------------------------------
if(NOT ANDROID)
  add_executable(shizuka_cli cli/main.cpp)
  set_target_properties(shizuka_cli PROPERTIES OUTPUT_NAME shizuka)
  target_link_libraries(shizuka_cli PRIVATE shizuka)
endif()

# --- Android JNI library -------------------------------------------------------------------------
if(ANDROID)
  add_library(shizuka_jni SHARED engine/src/jni.cpp)
  set_target_properties(shizuka_jni PROPERTIES OUTPUT_NAME shizuka)
  # Google Play 16 KB page-size alignment (NDK r28 default; explicit for older NDKs).
  target_link_options(shizuka_jni PRIVATE "-Wl,-z,max-page-size=16384")
  target_link_libraries(shizuka_jni PRIVATE shizuka log)
  target_link_options(shizuka_jni PRIVATE -Wl,--gc-sections -s)
endif()

# --- Tests + fuzzer ------------------------------------------------------------------------------
# Built only with -DSHIZUKA_TESTS=ON; run them with ctest.
if(SHIZUKA_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/tests.cpp")
  enable_testing()
  add_executable(shizuka_tests tests/tests.cpp)
  target_compile_definitions(shizuka_tests PRIVATE SHIZUKA_EMBED_LUA
    SHIZUKA_TEST_CORPUS="${CMAKE_CURRENT_SOURCE_DIR}/tests/lua_corpus")
  target_link_libraries(shizuka_tests PRIVATE shizuka lua53)
  add_test(NAME shizuka_tests COMMAND shizuka_tests)

  add_executable(shizuka_fuzz tests/fuzz.cpp)
  target_compile_definitions(shizuka_fuzz PRIVATE SHIZUKA_EMBED_LUA)
  target_link_libraries(shizuka_fuzz PRIVATE shizuka lua53)
  add_test(NAME shizuka_fuzz COMMAND shizuka_fuzz 3000)
  set_tests_properties(shizuka_tests shizuka_fuzz PROPERTIES TIMEOUT 300)
endif()
