#!/bin/sh
# The routes that check a package on the ESP8266's 4 KB loop stack (TRAPS T12), held to the depth of the one that checks it
# with the least stack, POST /api/themes/select:
#   - POST /api/themes/location with "allow": true (the grant), on the first device run of the consent for the location
#     (#230) it left 560 bytes of that stack free (`contstk` in /api/status), when it read the whole theme;
#   - GET /api/themes (the list), when it has to check a package itself: the first list after an update, when the lines of
#     the index have no hosts, checks every package, and on a device left 368 bytes free (it had 1,104 before the list);
#   - POST /api/themes/install and /api/themes/delete, which are deeper than the select today, and are held to the
#     difference they have today, so that they do not get deeper.
# A frame put back into one of these paths (an index entry, a summary or a parsed theme on the stack, a second reader next
# to the one in validate()) fails here and not on the device.
#   sh tests/theme/check_grant_stack.sh [bytes the grant and the list may be deeper than the select]
#
# What is measured: for the handler of each route, the deepest chain of calls below it, as the sum of the
# frames GCC reports (-fstack-usage, joined by -fcallgraph-info=su; tests/theme/stack_path.py says what the sum
# leaves out). ThemeWeb.cpp is built as the route tests build it, on the stand-in web server and file system of
# tests/theme/webshim, 32-bit, -Os like the device image.
#
# A chain that stops short measures less than the route does, and a smaller number passes every budget. So every
# chain must reach Package::validate(): the parse of the package is the bottom of each of these routes. A route whose
# chain does not reach it fails the check, whatever its number is. The list is the case that needs it: in some builds
# GCC leaves no call edge from listThemes() to inspectInto() (the call is in the source), and the chain below
# listThemes() then misses the whole check of a package (1140 B where it is 3472 B). The list is therefore measured
# twice, as the chain below listThemes() and as the frame of listThemes() plus the chain below inspectInto(), the
# function that checks one package for it; the larger is the list's depth, and the chain that checks a package
# (one of the two) must reach Package::validate().
#
# Why the select is the budget, and why a difference and not a number: frame sizes move with the compiler by
# tens of bytes, so a fixed number goes stale (the render-stack check says the same of its limits). The
# difference between two routes built by the same compiler does not. The select is the lightest route that checks
# a package, because its one frame holds the reader and the summary. The same chain, for the build of this
# check at the time of writing (the list is listThemes(): its frame and the check of each package below it):
#                   select   grant   install   delete   list
#   GCC 15.2 -m32     2960    3008     3232      3168    3680   (before the list's check was lightened)
#   GCC 15.2 -m32     2960    3008     3232      3168    2976   (now, with inspectListed(): the summary on the heap)
#   xtensa 10.3       2400    2384     2608      2640    3008   (before; env smalltv, a firmware build with
#                                                              -fstack-usage -fcallgraph-info=su; this script does not run it)
#   xtensa 10.3       2400    2384     2608      2640    2384   (now)
# The frames above Package::validate() in the list's chain (listThemes(), inspectInto(), and what checks the package) add up
# to 1152 B before and 448 B now on GCC 15.2, and 928 B before and 304 B now on xtensa.
# The grant that read the whole theme into its own frame was 416-432 B deeper than the select (4c690224); a grant that
# holds the summary in its own frame is 128 B deeper than the select on GCC 15.2 and fails (hence the summary on the
# heap, grantVerdict()). The list that checked a package through inspectInstalledTheme() (its entry of 5 strings, the
# reader and the summary in its frame, on top of listThemes() and inspectInto()) was 720 B deeper than the select on
# GCC 15.2 and 608 B on xtensa. The allowance of the grant and the list is 64 B, the noise of a handler frame.
# The install and the delete read the package through code that is not changed here, and are 272 and 208 B deeper
# than the select on GCC 15.2 (208 and 240 B on xtensa): their budgets are those differences, not more.
limit=${1:-64}
install_limit=272
delete_limit=208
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
python3 -I tests/theme/stack_path.py "$out" 'selectTheme()' 'setLocationConsent()' 'finishUpload()' 'deleteTheme()' 'listThemes()' 'inspectInto(' > "$out/chains.txt"

# depth <function>: the deepest chain below it, in bytes ("" if the tool printed none)
depth() { awk -v f="$1" '$1 == "DEPTH" && $2 == f { print $3 }' "$out/chains.txt"; }
# frame <function>: its own frame, the first line below its DEPTH line
frame() { awk -v f="$1" '$1 == "DEPTH" { show = ($2 == f); n = 0; next } show && ++n == 1 { print $1 }' "$out/chains.txt"; }
# chain <function>: the lines of its chain
chain() { awk -v f="$1" '$1 == "DEPTH" { show = ($2 == f) } show' "$out/chains.txt"; }
# reaches <function>: does its chain go down to the parse of a package?
reaches() { chain "$1" | grep -q 'Package::validate'; }

fail=0
for f in 'selectTheme()' 'setLocationConsent()' 'finishUpload()' 'deleteTheme()'; do
  [ -n "$(depth "$f")" ] || { echo "stack check: no depth for $f in $out/chains.txt"; exit 1; }
  if ! reaches "$f"; then
    echo "stack check: the chain below $f does not reach Package::validate(): it measures less than the route does; its chain:"
    chain "$f"
    fail=1
  fi
done
[ -n "$(depth 'listThemes()')" ] && [ -n "$(depth 'inspectInto(')" ] || { echo "stack check: no depth for listThemes() or inspectInto() in $out/chains.txt"; exit 1; }
select=$(depth 'selectTheme()')
grant=$(depth 'setLocationConsent()')
install=$(depth 'finishUpload()')
delete=$(depth 'deleteTheme()')
plain=$(depth 'listThemes()')
via=$(( $(frame 'listThemes()') + $(depth 'inspectInto(') ))
list=$plain
[ "$via" -gt "$list" ] && list=$via
# the chain that checks a package: the plain one, or the frame of listThemes() and the chain of inspectInto()
if ! reaches 'listThemes()' && ! reaches 'inspectInto('; then
  echo "stack check: neither the chain below listThemes() nor the one below inspectInto() reaches Package::validate(): the list's depth is not measured; the chain of listThemes():"
  chain 'listThemes()'
  fail=1
fi
echo "select: $select B, grant: $grant B (+$((grant - select)), at most +$limit), list: $list B (+$((list - select)), at most +$limit; listThemes() alone $plain B, its frame + inspectInto() $via B)"
echo "install: $install B (+$((install - select)), at most +$install_limit), delete: $delete B (+$((delete - select)), at most +$delete_limit)"
[ "$grant" -le $((select + limit)) ] || { echo "OVER: the grant is $((grant - select)) B deeper than the select (at most $limit B allowed); its chain:"; chain 'setLocationConsent()'; fail=1; }
if [ "$list" -gt $((select + limit)) ]; then
  echo "OVER: the list is $((list - select)) B deeper than the select (at most $limit B allowed); its chain (the frame of listThemes() and the chain of inspectInto(), when GCC drew no edge between them):"
  chain 'listThemes()'
  chain 'inspectInto('
  fail=1
fi
[ "$install" -le $((select + install_limit)) ] || { echo "OVER: the install is $((install - select)) B deeper than the select (at most $install_limit B allowed, its difference today); its chain:"; chain 'finishUpload()'; fail=1; }
[ "$delete" -le $((select + delete_limit)) ] || { echo "OVER: the delete is $((delete - select)) B deeper than the select (at most $delete_limit B allowed, its difference today); its chain:"; chain 'deleteTheme()'; fail=1; }
if [ "$fail" -ne 0 ]; then
  echo "stack check of the routes that read a package: FAILED"
  exit 1
fi
echo "stack check of the routes that read a package: ok"
