#!/bin/sh
# POST /api/themes/location with "allow": true checks the installed package (Package::validate(), as the select
# does) on the ESP8266's 4 KB loop stack (TRAPS T12). On the first device run of the consent for the location (#230)
# it left 560 bytes of that stack free (`contstk` in /api/status), when it read the whole theme; an install left
# 688-720. This holds the grant to the depth of the route that checks a package with the least stack,
# POST /api/themes/select, so a frame put back into the grant's own path (an index entry, a summary or a parsed
# theme on the stack, a second reader next to the one in validate()) fails here and not on the device.
#   sh tests/theme/check_grant_stack.sh [bytes the grant may be deeper than the select]
#
# What is measured: for the handler of each route, the deepest chain of calls below it, as the sum of the
# frames GCC reports (-fstack-usage, joined by -fcallgraph-info=su; tests/theme/stack_path.py says what the sum
# leaves out). ThemeWeb.cpp is built as the route tests build it, on the stand-in web server and file system of
# tests/theme/webshim, 32-bit, -Os like the device image.
#
# Why the select is the budget, and why a difference and not a number: frame sizes move with the compiler by
# tens of bytes, so a fixed number goes stale (the render-stack check says the same of its limits). The
# difference between two routes built by the same compiler does not. The select is the lightest route that checks
# a package, because its one frame holds the reader and the summary; the same chain, for the build of this
# check at the time of writing (the list is listThemes(): its frame and the check of each package below it):
#                   select   grant   install   delete   list
#   GCC 15.2 -m32     2992    3008     3264      3216    3776
#   xtensa 10.3       2400    2384     2608      2640    3024   (env smalltv, a firmware build with -fstack-usage
#                                                              -fcallgraph-info=su; this script does not run it)
# The grant that read the whole theme into its own frame was 416-432 B deeper than the select (4c690224); a grant that
# holds the summary in its own frame is 128 B deeper than the select on GCC 15.2 and fails (hence the summary on the
# heap, grantVerdict()). The allowance is 64 B, the noise of a handler frame.
limit=${1:-64}
set -eu
cd "$(dirname "$0")/../.."
THEME_JSON_INCLUDE=.pio/libdeps/smalltv_esp32_8mb/ArduinoJson/src
out=/tmp/smalltv-grant-stack
mkdir -p "$out"
rm -f "$out"/*
for unit in ThemeWeb ThemePackage ThemeEngine; do
  c++ -m32 -malign-double -Os -std=c++11 -Wno-unused-parameter -fstack-usage -fcallgraph-info=su \
    -DSMALLTV_ESP8266 -DSMALLTV_FAMILY_ESP8266 -DWITH_RAIN=0 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 \
    -include tests/fuzz/shim/progmem.h -Itests/theme/webshim -Itests/theme/modeshim -Itests/fuzz/shim -Isrc -Isrc/features/theme \
    -I"$THEME_JSON_INCLUDE" -c "src/features/theme/$unit.cpp" -o "$out/$unit.o"
done
python3 -I tests/theme/stack_path.py "$out" 'setLocationConsent()' 'selectTheme()' > "$out/chains.txt"
grant=$(awk '$1 == "DEPTH" && $2 == "setLocationConsent()" { print $3 }' "$out/chains.txt")
select=$(awk '$1 == "DEPTH" && $2 == "selectTheme()" { print $3 }' "$out/chains.txt")
[ -n "$grant" ] && [ -n "$select" ] || { echo "grant stack check: no depth in $out/chains.txt"; exit 1; }
echo "select: $select B, grant: $grant B (the grant may be at most $limit B deeper)"
if [ "$grant" -gt $((select + limit)) ]; then
  echo "OVER: the grant is $((grant - select)) B deeper than the select; its chain:"
  awk '$1 == "DEPTH" { show = ($2 == "setLocationConsent()") } show' "$out/chains.txt"
  echo "grant stack check: FAILED"
  exit 1
fi
echo "grant stack check: ok"
