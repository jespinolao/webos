#!/bin/bash
# tests/relay/run.sh : the film's relay (src/core/hproxy.c over src/core/net.c and the host's libcurl) against a file
# server that cuts, goes quiet, lets its addresses expire or refuses connections. SB_CURL_INC: where curl's headers are
# when the system has none (the webOS SDK's usr/include)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-misleading-indentation -O1 -g ${SB_ASAN:+-fsanitize=address} \
  -I"$ROOT/tests/relay/stub" -I"$ROOT/src" -I"$ROOT/third_party/cjson" ${SB_CURL_INC:+-idirafter "$SB_CURL_INC"} \
  "$ROOT/tests/relay/relay_test.c" "$ROOT/src/core/net.c" "$ROOT/third_party/cjson/cJSON.c" \
  -lm -lpthread -ldl -o "$ROOT/build/relay_test"
SB_RELAY_HUSH_MS=500 SB_RELAY_CONNECT_MS=700 "$ROOT/build/relay_test" "$@"
