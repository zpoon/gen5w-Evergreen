#!/bin/sh
# Host test of libev6aac's converter set-up: src/ev6aac/ev6aac.c built with -DHOST against stand-in
# codec libraries (src/ev6aac/test/ev6aac_test.c).   sh tools/test-ev6aac.sh   (needs cc)
set -eu
ROOT=$(CDPATH='' cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
"${CC:-cc}" -O1 -pthread -Wall -o "$T/ev6aac_test" "$ROOT/src/ev6aac/test/ev6aac_test.c"
"$T/ev6aac_test"
