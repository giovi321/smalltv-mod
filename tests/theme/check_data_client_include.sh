#!/bin/sh
# tests/theme/run_data_client.sh run alone, with no THEME_JSON_INCLUDE and no
# .pio/libdeps (a fresh clone): it must say what is missing and exit non-zero,
# not hand the compiler an empty -I and stop on an error about a header.
# The script runs from a copy in an empty directory (the sources are links to
# this checkout), so the checkout's own .pio/libdeps cannot be found.
# Exit 1 = a check failed.
set -u
cd "$(dirname "$0")/../.."
root=$(pwd)
work=$(mktemp -d /tmp/smalltv-data-client-include.XXXXXX)
cleanup() {   # only what this script made: links, copies and its own empty directories
  rm -f "$work/src" "$work/tests/theme/run_data_client.sh" "$work/tests/theme/test_data_client.cpp" "$work/tests/theme/netshim" "$work"/out-*
  rmdir "$work/inc" "$work/tests/theme" "$work/tests" "$work" 2>/dev/null
  return 0
}
trap cleanup EXIT
mkdir -p "$work/tests/theme" "$work/inc"
cp tests/theme/run_data_client.sh "$work/tests/theme/run_data_client.sh"
ln -s "$root/src" "$work/src"
ln -s "$root/tests/theme/test_data_client.cpp" "$work/tests/theme/test_data_client.cpp"
ln -s "$root/tests/theme/netshim" "$work/tests/theme/netshim"
failed=0
checks=0
check() {   # check <name> <command that succeeds when the check holds>
  checks=$((checks + 1))
  if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi
}

for variant in unset empty; do
  out="$work/out-$variant"
  if [ "$variant" = unset ]; then
    env -u THEME_JSON_INCLUDE sh "$work/tests/theme/run_data_client.sh" > "$out" 2>&1
  else
    THEME_JSON_INCLUDE= sh "$work/tests/theme/run_data_client.sh" > "$out" 2>&1
  fi
  code=$?
  echo "--- THEME_JSON_INCLUDE $variant: exit $code, output:"
  sed 's/^/    /' "$out"
  check "$variant: exit code is not 0" "[ $code -ne 0 ]"
  check "$variant: the message names THEME_JSON_INCLUDE" "grep -q 'THEME_JSON_INCLUDE' '$out'"
  check "$variant: the first line says ArduinoJson was not found" "head -n 1 '$out' | grep -q 'ArduinoJson was not found'"
  check "$variant: the compiler was not started" "! grep -q -e 'error:' -e 'fatal error' -e 'No such file' '$out'"
done

# With the include set (to a directory with no ArduinoJson in it) the script goes on to the
# compiler: its own message must not be the one shown.
THEME_JSON_INCLUDE="$work/inc" sh "$work/tests/theme/run_data_client.sh" > "$work/out-set" 2>&1
check "set: the script goes on to the compiler" "grep -q 'ArduinoJson.h' '$work/out-set'"
check "set: the missing-include message is not shown" "! grep -q 'was not found' '$work/out-set'"

echo "check_data_client_include: $checks checks, $failed failed (checkout $root)"
[ "$failed" -eq 0 ]
