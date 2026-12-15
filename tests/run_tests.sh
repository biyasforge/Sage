#!/bin/bash
# Builds and runs Sage's game-independent unit tests on a desktop host. Usage: bash tests/run_tests.sh
set -e
cd "$(dirname "$0")/.."
JSON_INC="${JSON_INC:-/home/claude/ext/json/single_include}"
pure=()
for f in src/Persona.cpp src/Character.cpp src/ApiProtocol.cpp src/CodexProtocol.cpp src/BuiltinProtocol.cpp src/TtsProtocol.cpp src/VoiceCatalog.cpp src/Report.cpp src/Narration.cpp; do [ -e "$f" ] && pure+=("$f"); done
${CXX:-g++} -std=c++20 -Wall -Wextra -Wno-missing-field-initializers -Isrc -Itests -I"$JSON_INC" tests/test_*.cpp "${pure[@]}" -o tests/sage_tests
./tests/sage_tests "$@"
