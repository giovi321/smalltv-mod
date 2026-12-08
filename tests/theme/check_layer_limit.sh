#!/bin/sh
# The layer limit of a build (THEME_MAX_LAYERS, default 40), checked on the
# compiled engine, not on the source text:
#   1. No flag, and -DTHEME_MAX_LAYERS=40, give the same object file (the
#      default is 40, and the error text is built from the same number).
#   2. The object file says "at most N layers" for the limit it was built with,
#      and for no other.
#   3. A limit of 0 or 256 or more does not compile (a show rule keeps its layer
#      in one byte, so 255 is the most a layer index can name); 1 and 255 do.
#   4. The stack frame of render() holds one 2-byte handle per layer: 8 more
#      layers cost 16 bytes (the compiler may round up by one 16-byte step).
#      The two frames are printed: the figure for the stack cost of the default.
#      No other function's frame depends on the limit.
#   sh tests/theme/check_layer_limit.sh [lowered limit]      (default 32)
set -eu
cd "$(dirname "$0")/../.."
LOWERED=${1:-32}
THEME_JSON_INCLUDE=.pio/libdeps/smalltv_esp32_8mb/ArduinoJson/src
out=/tmp/smalltv-layer-limit
mkdir -p "$out"
# Same flags as check_render_stack.sh: 32-bit, -O2, with the stack usage file.
build() {  # build <name> [flags...]
  name=$1
  shift
  rm -f "$out/$name.o" "$out/$name.su" "$out/$name.cpp.su"
  c++ -m32 -O2 -std=c++11 -fstack-usage "$@" -Isrc/features/theme -I"$THEME_JSON_INCLUDE" \
    -c src/features/theme/ThemeEngine.cpp -o "$out/$name.o"
}
frame() {  # frame <name>: the stack bytes of render()
  su=$(ls "$out/$1.su" "$out/$1.cpp.su" 2>/dev/null | head -1)
  [ -n "$su" ] || { echo "layer limit check: no .su file for $1"; exit 1; }
  grep -F "smalltv::render(" "$su" | head -1 | awk -F'\t' '{print $2}'
}

build default
build at40 -DTHEME_MAX_LAYERS=40
build lowered "-DTHEME_MAX_LAYERS=$LOWERED"

# 1. No flag is the same engine as the flag at 40.
cmp "$out/default.o" "$out/at40.o" || { echo "FAIL: -DTHEME_MAX_LAYERS=40 differs from no flag"; exit 1; }
echo "ok   no flag and 40 give the same object file"

# 2. The message names the limit in use, and only that one.
for spec in "default:40" "at40:40" "lowered:$LOWERED"; do
  name=${spec%:*}
  limit=${spec#*:}
  strings -a "$out/$name.o" | grep -qxF "expected an array of at most $limit layers" \
    || { echo "FAIL: $name.o does not say \"at most $limit layers\""; exit 1; }
  others=$(strings -a "$out/$name.o" | grep -c "expected an array of at most [0-9]* layers" || true)
  [ "$others" = 1 ] || { echo "FAIL: $name.o has $others layer-limit messages, expected 1"; exit 1; }
done
echo "ok   the message names the limit (40, and $LOWERED when lowered), once"

# 3. A limit that cannot work does not compile.
for bad in 0 256 1000 040 010 0x28 32u; do
  if c++ -m32 -std=c++11 -fsyntax-only -DTHEME_MAX_LAYERS=$bad -Isrc/features/theme -I"$THEME_JSON_INCLUDE" \
       src/features/theme/ThemeEngine.cpp 2> "$out/bad.txt"; then
    echo "FAIL: THEME_MAX_LAYERS=$bad compiled"
    exit 1
  fi
  grep -q "THEME_MAX_LAYERS" "$out/bad.txt" || { echo "FAIL: THEME_MAX_LAYERS=$bad failed, but not on the limit:"; cat "$out/bad.txt"; exit 1; }
done
# A leading zero or a 0x prefix is read by the compiler as octal or hex (040 is 32,
# 010 is 8, 0x28 is 40) while the error text and the tools read 40, 10 and a refusal:
# the build says "a plain decimal" instead of taking a limit nobody meant. 32u is a
# valid number to the compiler too (first digit fine, then a letter): digits only.
for bad in 040 010 0x28 32u; do
  c++ -m32 -std=c++11 -fsyntax-only -DTHEME_MAX_LAYERS=$bad -Isrc/features/theme -I"$THEME_JSON_INCLUDE" \
    src/features/theme/ThemeEngine.cpp 2> "$out/bad.txt" || true
  grep -q "plain decimal" "$out/bad.txt" || { echo "FAIL: THEME_MAX_LAYERS=$bad was not refused as not a plain decimal:"; cat "$out/bad.txt"; exit 1; }
done
for good in 1 8 32 40 255; do
  c++ -m32 -std=c++11 -fsyntax-only -DTHEME_MAX_LAYERS=$good -Isrc/features/theme -I"$THEME_JSON_INCLUDE" \
    src/features/theme/ThemeEngine.cpp
done
echo "ok   0, 256, 1000, 040, 010, 0x28 and 32u do not compile (the last four as not a plain decimal); 1, 8, 32, 40 and 255 do"

# 4. The stack cost of the default against the lowered limit: 2 bytes a layer, in render() and nowhere else.
fdefault=$(frame default)
flowered=$(frame lowered)
want=$(( (40 - LOWERED) * 2 ))
echo "render() frame: $flowered B at $LOWERED layers, $fdefault B at 40 (handles: 2 B x layers; expected +$want B)"
# The compiler rounds a frame to its stack alignment, so allow one step of 16 B
# above the exact figure; a frame that does not grow at all (a fixed array) fails.
[ $((fdefault - flowered)) -ge "$want" ] && [ $((fdefault - flowered)) -le $((want + 16)) ] \
  || { echo "FAIL: render() grew by $((fdefault - flowered)) B, expected $want B"; exit 1; }
# No other function's frame moves with the limit.
for name in default lowered; do
  su=$(ls "$out/$name.su" "$out/$name.cpp.su" 2>/dev/null | head -1)
  grep -vF "smalltv::render(" "$su" | awk -F'\t' '{print $1 "\t" $2}' | sed 's/^[^:]*:[0-9]*:[0-9]*://' | sort > "$out/$name.frames"
done
cmp "$out/default.frames" "$out/lowered.frames" || { echo "FAIL: another function's frame depends on the limit"; exit 1; }
echo "ok   only render() changes with the limit"
echo "layer limit check: ok"
