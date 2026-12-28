#!/bin/bash
# tests/recover/run.sh : what the player does when a film stops for its server's sake (src/core/recover.c)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -Wall -Wextra -Werror -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/recover/recover_test.c" "$ROOT/src/core/recover.c" -lm -o "$ROOT/build/recover_test"
"$ROOT/build/recover_test"
