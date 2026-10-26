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

"$cxx" -std=gnu++20 -O1 -g -Wall -Wextra -Werror -Wshadow -fsanitize=address,undefined \
  -I"$src" -I"$here" \
  "$here"/test_main.cpp "$here"/test_codec.cpp \
  "$src"/midi_parser.cpp "$src"/midi_encoder.cpp \
  -o "$build/codec_tests"

"$build/codec_tests"
