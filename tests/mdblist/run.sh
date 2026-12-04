#!/bin/bash
# tests/mdblist/run.sh : MDBList (src/core/mdblist.c) against a stand-in MDBList: the key, playback, marks by hand
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -Wno-unused-parameter -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/mdblist/test_mdblist.c" "$ROOT/src/core/mdblist.c" "$ROOT/third_party/cjson/cJSON.c" -lm -lpthread -o "$ROOT/build/mdblist_test"
"$ROOT/build/mdblist_test"
