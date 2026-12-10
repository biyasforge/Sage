#!/bin/bash
# Syntax-checks the game layer against CommonLibSSE-NG headers (clang, MinGW target).
# Usage: bash tests/check_game.sh [src/File.cpp | File.cpp ...]   (no argument = every src/*.cpp)
# Counts every error beyond the harness's known baseline (header incompatibilities of the Linux toolchain),
# including errors reported inside library templates that our code instantiated.
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT/src"
CXX="$(cat /tmp/cxx.txt)"
FLAGS="$(tr '\n' ' ' < /tmp/flags.txt) -I../include -I/home/claude/ext/json/single_include"
compile() { $CXX $FLAGS "-Dstatic_assert(...)=" -ferror-limit=0 -include /tmp/shim.h -include pch.h "$1" 2>&1; }
probe=$(mktemp --suffix=.cpp -p "$ROOT/src")
echo "" > "$probe"
baseline=$(compile "$probe" | grep -c "error:")
rm -f "$probe"
files=()
if [ $# -eq 0 ]; then files=(*.cpp); else
  for f in "$@"; do f="${f#src/}"; f="${f#$ROOT/src/}"
    [ -f "$f" ] || { echo "== $f: FILE NOT FOUND"; exit 2; }
    files+=("$f"); done
fi
total=0
for f in "${files[@]}"; do
  out=$(compile "$f")
  n=$(( $(echo "$out" | grep -c "error:") - baseline ))
  (( n < 0 )) && n=0
  total=$((total+n))
  echo "== $f: $n error(s) beyond baseline"
  (( n > 0 )) && echo "$out" | grep -E "error:" | grep -v -E "type_traits:|SimpleMath.h:" | head -25
done
echo "TOTAL plugin-source errors: $total"
