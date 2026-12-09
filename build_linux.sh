#!/bin/sh
# LLM maintained
#
# Builds the skcc command line tool into build/skcc with the system C
# compiler (cc, or $CC), without cmake or fibs. The tool is a unity build:
# src/app/main.c includes the whole compiler.
set -e
cd "$(dirname "$0")"
mkdir -p build
${CC:-cc} -std=c99 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wno-unused-parameter \
    -Isrc -o build/skcc src/app/main.c -lm
echo "build_linux.sh: build/skcc"
