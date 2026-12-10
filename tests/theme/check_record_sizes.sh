#!/bin/sh
# The size of the records a running theme holds once for every layer, on the device (issue #183): sizeof(Layer) and
# sizeof(LayerState).
#
# ThemeEngine.h ends with static_asserts on both, switched on by the firmware build for the ESP8266 (ARDUINO and
# SMALLTV_ESP8266) or by a host build that says -DSMALLTV_DEVICE_LAYOUT (with -m32 -malign-double, the device's layout). The
# firmware build proves the numbers on the device's compiler; this script proves that the asserts are there, fire when a number is
# wrong, and stay off in the builds that are not the device's (the fuzz and host builds define SMALLTV_ESP8266 without ARDUINO, and
# are 64-bit).
#
# The numbers are read from the header (`sizeof(smalltv::Layer) == N`), not written in this script: the number changes in the
# commit that changes the record, and this script then holds at every commit without an edit of its own. A header whose number
# is wrong for the record does not compile with the device layout (check 1), so a changed number fails here; a header that has no
# assert on a record fails here too.
#   1. the header compiles with the device layout flags
#   2. for each record: a copy of the header in which its number is one more does NOT compile, and the compiler names the record
#      (sizeof(Layer) or sizeof(LayerState)): the assert fires, and it is not a compile error of something else
#   3. the header compiles as a plain 64-bit host build with only -DSMALLTV_ESP8266
#   4. the header compiles as the firmware build defines it (ARDUINO and SMALLTV_ESP8266, 32-bit, double aligned), and for each
#      record the copy with the wrong number does not, and the message names the record
#   5. the device layout asked for on a 64-bit host does not compile, and the message says the layout is a 32-bit one
# Exit 1 if any of these is not so. Nothing under the repository is written: the copies are made in a scratch folder.
set -u
cd "$(dirname "$0")/../.."
T=$(mktemp -d /tmp/smalltv-record-sizes.XXXXXX)
trap 'rm -rf "$T"' EXIT
printf '#include "ThemeEngine.h"\n' > "$T/probe.cpp"
HEADER=src/features/theme/ThemeEngine.h
DEVICE="-m32 -malign-double"
FIRMWARE="-DARDUINO=10819 -DSMALLTV_ESP8266"
bad=0
say() { echo "$1"; }

# 1
if c++ $DEVICE -DSMALLTV_DEVICE_LAYOUT -std=c++11 -fsyntax-only -Isrc/features/theme "$T/probe.cpp" > "$T/1.log" 2>&1; then
  say "ok   the header compiles with the device layout (-DSMALLTV_DEVICE_LAYOUT -m32 -malign-double)"
else
  say "FAIL the header does not compile with the device layout:"; head -n 12 "$T/1.log"; bad=1
fi

# 3
if c++ -std=c++11 -DSMALLTV_ESP8266 -fsyntax-only -Isrc/features/theme "$T/probe.cpp" > "$T/3.log" 2>&1; then
  say "ok   the header compiles as a plain 64-bit host build with -DSMALLTV_ESP8266 (the check stays off)"
else
  say "FAIL the header does not compile as a plain host build with -DSMALLTV_ESP8266 (the check must stay off):"; head -n 12 "$T/3.log"; bad=1
fi

# 4, the header itself
if c++ $DEVICE $FIRMWARE -std=c++11 -fsyntax-only -Isrc/features/theme "$T/probe.cpp" > "$T/4.log" 2>&1; then
  say "ok   the header compiles as the firmware build defines it (ARDUINO, SMALLTV_ESP8266, 32-bit)"
else
  say "FAIL the header does not compile as the firmware build defines it:"; head -n 12 "$T/4.log"; bad=1
fi

# 2 and 4, for one record: its name. Its number is the one in the header; the wrong one is that number plus one.
check_record() {
  name=$1
  right=$(sed -n "s/.*sizeof(smalltv::$name) == \([0-9][0-9]*\).*/\1/p" "$HEADER" | head -n 1)
  if [ -z "$right" ]; then
    say "FAIL there is no assert on sizeof(smalltv::$name) == <number> in $HEADER"; bad=1
    return
  fi
  wrong=$((right + 1))
  mkdir "$T/$name"
  sed "s/sizeof(smalltv::$name) == $right/sizeof(smalltv::$name) == $wrong/" "$HEADER" > "$T/$name/ThemeEngine.h"
  # A copy that is the header itself would pass by luck of nothing: say so if sed changed nothing.
  if cmp -s "$HEADER" "$T/$name/ThemeEngine.h"; then
    say "FAIL the copy with $name at $wrong is the header itself"; bad=1
  fi
  if c++ $DEVICE -DSMALLTV_DEVICE_LAYOUT -std=c++11 -fsyntax-only -I"$T/$name" -Isrc/features/theme "$T/probe.cpp" > "$T/2-$name.log" 2>&1; then
    say "FAIL the header with $name at $wrong still compiles with the device layout: nothing checks sizeof($name)"; bad=1
  elif grep -q "sizeof($name)" "$T/2-$name.log"; then
    say "ok   the header with $name at $wrong (the header says $right) does not compile, and the message names sizeof($name)"
  else
    say "FAIL the header with $name at $wrong does not compile, but not at the assert on sizeof($name):"; head -n 12 "$T/2-$name.log"; bad=1
  fi
  if c++ $DEVICE $FIRMWARE -std=c++11 -fsyntax-only -I"$T/$name" -Isrc/features/theme "$T/probe.cpp" > "$T/4-$name.log" 2>&1; then
    say "FAIL the header with $name at $wrong still compiles as the firmware build defines it: the guard does not turn the check on there"; bad=1
  elif grep -q "sizeof($name)" "$T/4-$name.log"; then
    say "ok   the header with $name at $wrong does not compile as the firmware build defines it, and the message names sizeof($name)"
  else
    say "FAIL the header with $name at $wrong does not compile as the firmware build defines it, but not at the assert on sizeof($name):"; head -n 12 "$T/4-$name.log"; bad=1
  fi
}
check_record Layer
check_record LayerState

# 5: the device layout asked for on a 64-bit host: the header says that the layout is a 32-bit one (and not only that a size is wrong).
if c++ -DSMALLTV_DEVICE_LAYOUT -std=c++11 -fsyntax-only -Isrc/features/theme "$T/probe.cpp" > "$T/5.log" 2>&1; then
  say "FAIL the header compiles with -DSMALLTV_DEVICE_LAYOUT on a 64-bit host: the device layout is a 32-bit one"; bad=1
elif grep -q "32-bit" "$T/5.log"; then
  say "ok   the header with -DSMALLTV_DEVICE_LAYOUT does not compile on a 64-bit host, and the message says the layout is a 32-bit one"
else
  say "FAIL the header with -DSMALLTV_DEVICE_LAYOUT on a 64-bit host does not compile, but not at the 32-bit assert:"; head -n 12 "$T/5.log"; bad=1
fi

if [ "$bad" -ne 0 ]; then
  say "record size check: FAILED"
  exit 1
fi
say "record size check: ok"
