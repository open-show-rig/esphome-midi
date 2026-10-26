#!/usr/bin/env bash
# Build and run the codec unit tests with the host compiler.
# Usage (from anywhere): bash esphome_midi/tests/unit/run.sh
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
src="$here/../../components/midi"
build="$here/build"
mkdir -p "$build"

cxx="${CXX:-}"
if [ -z "$cxx" ]; then
  for c in g++ c++ clang++; do
    if command -v "$c" >/dev/null 2>&1; then
      cxx="$c"
      break
    fi
  done
fi
if [ -z "$cxx" ]; then
  echo "No host C++ compiler found (tried g++, c++, clang++)" >&2
  exit 2
fi

flags=(-std=gnu++20 -O1 -g -Wall -Wextra -Werror -Wshadow -fsanitize=address,undefined)

echo "== codec tests (standard headers only)"
"$cxx" "${flags[@]}" \
  -I"$src" -I"$here" \
  "$here"/test_main.cpp "$here"/test_codec.cpp \
  "$src"/midi_parser.cpp "$src"/midi_encoder.cpp \
  -o "$build/codec_tests"
"$build/codec_tests"

# Glue tests: MidiPort, triggers, actions and the RX queue, built against ESPHome core headers on the host.
# Set ESPHOME_SRC to an ESPHome source checkout; by default the workspace's reference/esphome is used.
esphome_src="${ESPHOME_SRC:-$here/../../../reference/esphome}"
if [ ! -f "$esphome_src/esphome/core/helpers.h" ]; then
  echo "== glue tests skipped: no ESPHome source at $esphome_src (set ESPHOME_SRC)"
  exit 0
fi
glue_includes=(-DESPHOME_LOG_LEVEL=7 -I"$here/host_stub" -I"$esphome_src" -I"$src" -I"$here")
echo "== glue compile-only check (against $esphome_src)"
"$cxx" "${flags[@]}" "${glue_includes[@]}" -fsyntax-only \
  "$here"/glue_compile_only.cpp "$src"/virtual_port.cpp
echo "== glue tests (against $esphome_src)"
"$cxx" "${flags[@]}" "${glue_includes[@]}" \
  "$here"/test_main.cpp "$here"/glue_check.cpp "$here"/host_stub/core_stubs.cpp \
  "$src"/midi_port.cpp "$src"/midi_parser.cpp "$src"/midi_encoder.cpp \
  -o "$build/glue_tests"
# ESPHome's CallbackManager never frees large callbacks (firmware objects live forever), so leak checks are off.
ASAN_OPTIONS=detect_leaks=0 "$build/glue_tests"
