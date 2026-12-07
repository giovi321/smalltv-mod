#!/bin/sh
# The size check at the end of ThemeEngine.h (issue #183): the records a running theme holds for every layer,
# sizeof(Layer) and sizeof(LayerState), are held to their size on the device. The check is a static_assert that
# applies to the firmware build (ARDUINO and SMALLTV_ESP8266) and to a host build that asks for the device layout
# (-DSMALLTV_DEVICE_LAYOUT -m32 -malign-double). This script shows that it works, on the host:
#   1. the header compiles with the device layout (the sizes are the ones the asserts name);
#   2. the same header, in a scratch folder, with the number of LayerState changed to one more, does NOT compile,
#      and the compiler's message names sizeof(LayerState): the assert fires (it is not a compile error of
#      something else);
#   3. the header compiles as a plain 64-bit host build with only -DSMALLTV_ESP8266, as the fuzz builds do: the
#      check stays narrow and does not turn on for a host build of the firmware's code.
# Exits non-zero if (1) or (3) fails, or if (2) does not fail the right way.
set -u
cd "$(dirname "$0")/../.."
CXX=${CXX:-c++}
THEME=src/features/theme
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
status=0

if $CXX -std=c++11 -x c++ -fsyntax-only -m32 -malign-double -DSMALLTV_DEVICE_LAYOUT -I$THEME $THEME/ThemeEngine.h > "$scratch/device.log" 2>&1; then
  echo "ok   device layout: ThemeEngine.h compiles"
else
  echo "FAIL device layout: ThemeEngine.h does not compile"
  cat "$scratch/device.log"
  status=1
fi

# The scratch copy of the header (a sed that writes to another file; nothing in the repository is changed).
cp $THEME/*.h "$scratch/"
sed 's/sizeof(smalltv::LayerState) == 48/sizeof(smalltv::LayerState) == 49/' $THEME/ThemeEngine.h > "$scratch/ThemeEngine.h"
if $CXX -std=c++11 -x c++ -fsyntax-only -m32 -malign-double -DSMALLTV_DEVICE_LAYOUT -I"$scratch" "$scratch/ThemeEngine.h" > "$scratch/wrong.log" 2>&1; then
  echo "FAIL wrong number: the size check did not fire (LayerState 49 compiled)"
  status=1
elif grep -q 'sizeof(LayerState)' "$scratch/wrong.log"; then
  echo "ok   wrong number: the size check fired and names sizeof(LayerState)"
else
  echo "FAIL wrong number: it did not compile, but not because of sizeof(LayerState):"
  head -n 8 "$scratch/wrong.log"
  status=1
fi

if $CXX -std=c++11 -x c++ -fsyntax-only -DSMALLTV_ESP8266 -I$THEME $THEME/ThemeEngine.h > "$scratch/host.log" 2>&1; then
  echo "ok   host build with SMALLTV_ESP8266 only: the check is off, ThemeEngine.h compiles"
else
  echo "FAIL host build with SMALLTV_ESP8266 only: ThemeEngine.h does not compile"
  cat "$scratch/host.log"
  status=1
fi
[ $status = 0 ] && echo "record size check: ok"
exit $status
