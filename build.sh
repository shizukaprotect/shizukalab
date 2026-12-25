#!/usr/bin/env bash
# ShizukaProtect - build the engine, CLI and tests on Linux/macOS.
# Requirements: cmake, a C++17 compiler (g++/clang++), zlib dev headers (the only compression dependency).
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
build_dir="${1:-$here/build}"
build_type="${BUILD_TYPE:-Release}"
# Tests are built and run when the tests/ folder is present; SHIZUKA_TESTS=OFF leaves them out.
if [ -f "$here/tests/tests.cpp" ]; then default_tests=ON; else default_tests=OFF; fi
tests="${SHIZUKA_TESTS:-$default_tests}"

cmake -S "$here" -B "$build_dir" \
  -DCMAKE_BUILD_TYPE="$build_type" \
  -DSHIZUKA_TESTS="$tests"

cmake --build "$build_dir" -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"

echo
echo "Built:"
echo "  CLI    : $build_dir/shizuka"
echo "  library: $build_dir/libshizuka.a"
if [ "$tests" = "ON" ]; then
  echo "  tests  : $build_dir/shizuka_tests   (run: $build_dir/shizuka_tests)"
  echo "  fuzzer : $build_dir/shizuka_fuzz"
  echo
  echo "Running tests..."
  "$build_dir/shizuka_tests"
fi
