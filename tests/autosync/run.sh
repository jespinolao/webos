#!/bin/bash
# tests/autosync/run.sh : when the subtitle's timing is corrected by itself while the film plays (src/core/autosync.c)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -Wall -Wextra -Werror -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/autosync/autosync_test.c" "$ROOT/src/core/autosync.c" -lm -o "$ROOT/build/autosync_test"
"$ROOT/build/autosync_test"
# a whole episode over the real matching
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-misleading-indentation -O2 -g ${SB_ASAN:+-fsanitize=address} -I"$ROOT/tests/relay/stub" -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/autosync/follow_test.c" "$ROOT/src/core/autosync.c" "$ROOT/src/core/subsync.c" "$ROOT/third_party/cjson/cJSON.c" -lm -lpthread -o "$ROOT/build/autosync_follow"
"$ROOT/build/autosync_follow"
