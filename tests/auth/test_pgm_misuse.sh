#!/bin/sh
# Text in flash (src/DigestAuth.h, PStr / DIGESTAUTH_P) must not be usable as
# plain text. On the ESP8266 a plain read of a PROGMEM string works only by luck
# (the core traps and emulates the byte load, slowly) or reads the wrong bytes,
# so the type system must refuse it. Each snippet below must FAIL to compile, and
# the controls must compile (so a failure is the misuse, not a typo in the test).
# The same rule holds in the firmware: PStr is a struct there too.
set -u
cd "$(dirname "$0")/../.."
T=${TMPDIR:-/tmp}/pgm-misuse.cpp
fails=0
n=0
# try <want: ok|refuse> <name> <statements>
try() {
  want=$1; name=$2; body=$3
  n=$((n + 1))
  printf '#include "DigestAuth.h"\n#include <stdio.h>\n#include <string.h>\nint main() {\n  %s\n  return 0;\n}\n' "$body" > "$T"
  if c++ -std=c++11 -Wall -Wextra -Werror -Wno-unused -Isrc -fsyntax-only "$T" > "$T.log" 2>&1; then got=ok; else got=refuse; fi
  if [ "$got" = "$want" ]; then
    echo "ok   $name ($got)"
  else
    echo "FAIL $name: wanted $want, got $got"
    head -5 "$T.log"
    fails=$((fails + 1))
  fi
}
try ok     "control: equalsNoCaseP reads flash text"   'bool b = digestauth::equalsNoCaseP("Digest", 6, DIGESTAUTH_P("Digest")); (void)b;'
try ok     "control: copyP reads flash text"           'char c[8]; digestauth::copyP(c, sizeof c, DIGESTAUTH_P("GET")); (void)c;'
try ok     "control: pLen reads flash text"            'size_t k = digestauth::pLen(DIGESTAUTH_P("x")); (void)k;'
try ok     "control: the RAM compare on plain text"    'bool b = digestauth::ctEqual("a", "a", 1); (void)b;'
try refuse "strlen of flash text"                     'size_t k = strlen(DIGESTAUTH_P("x")); (void)k;'
try refuse "flash text as a plain pointer"             'const char* q = DIGESTAUTH_P("x"); (void)q;'
try refuse "strcpy from flash text"                    'char c[4]; strcpy(c, DIGESTAUTH_P("x")); (void)c;'
try refuse "memcmp with flash text"                    'int d = memcmp(DIGESTAUTH_P("x"), "x", 1); (void)d;'
try refuse "the RAM compare given flash text"          'bool b = digestauth::ctEqual("a", DIGESTAUTH_P("a"), 1); (void)b;'
try refuse "flash text hashed as a piece"              'digestauth::Piece p = digestauth::piece(DIGESTAUTH_P("x")); (void)p;'
try refuse "flash text compared as a request value"    'bool b = digestauth::pieceEquals(digestauth::Piece{"x", 1}, DIGESTAUTH_P("x")); (void)b;'
try refuse "flash text to printf %s"                   'printf("%s", DIGESTAUTH_P("x"));'
if [ "$fails" = 0 ]; then
  echo "pgm misuse tests: $n cases, all as wanted"
  exit 0
fi
echo "pgm misuse tests: $fails of $n FAILED"
exit 1
