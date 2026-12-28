#!/bin/bash
# tests/dismiss/run.sh : the title page's Dismiss (screens/detail.c) over the real library and dismissals, driven with the remote's keys
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; B="$ROOT/build/dismiss"; mkdir -p "$B"
F="-std=c11 -D_GNU_SOURCE -DSB_WEBOS=1 -DSB_APP_ID=\"test\" -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I$ROOT/tests/dismiss/stub -I$ROOT/tests/profiles/stub -I$ROOT/src -I$ROOT/third_party/cjson"
# (the page asks the test for a title's details, not the library's own cache; ctype.h: SDL's own header brings it)
cc $F -w -include ctype.h -Dsb_meta_cached=own_meta_cached -Dsb_meta=own_meta -c "$ROOT/src/core/stremio.c" -o "$B/stremio.o" &
cc $F -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -c "$ROOT/src/screens/detail.c" -o "$B/detail.o" &
cc $F -w -c "$ROOT/src/core/notify.c" -o "$B/notify.o" & cc $F -w -c "$ROOT/third_party/cjson/cJSON.c" -o "$B/cjson.o" & cc $F -w -c "$ROOT/tests/dismiss/none.c" -o "$B/none.o" &
for j in $(jobs -p); do wait "$j"; done
cc $F -Wall -Wextra "$ROOT/tests/dismiss/test_dismiss.c" "$ROOT/tests/dismiss/stubs.c" "$B/stremio.o" "$B/detail.o" "$B/notify.o" "$B/cjson.o" "$B/none.o" -lz -lm -lpthread -o "$B/test"
"$B/test"
