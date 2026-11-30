#!/bin/sh
# hmac16Sha256() in src/DigestAuth.h handles a key of exactly 32 bytes (the key
# half and the pad half of one 64-byte SHA-256 block). A different kKeyLen would
# give a wrong HMAC without any error, so the header must refuse to compile with
# one. Each case below is a copy of the header with another kKeyLen; the copy is
# made in a temporary folder, never in src/.
#   control (32)      must compile, so a refusal is about the length, not a typo;
#   16, 24, 48, 64    must be refused, with a message that names kKeyLen.
set -u
cd "$(dirname "$0")/../.."
D=${TMPDIR:-/tmp}/keylen-test
mkdir -p "$D"
fails=0
n=0
try() {
  want=$1; len=$2
  n=$((n + 1))
  sed "s/constexpr size_t   kKeyLen      = 32;/constexpr size_t   kKeyLen      = $len;/" src/DigestAuth.h > "$D/DigestAuth.h"
  if ! grep -q "kKeyLen      = $len;" "$D/DigestAuth.h"; then
    echo "FAIL kKeyLen $len: the copy was not changed (the line in the header moved?)"
    fails=$((fails + 1))
    return
  fi
  printf '#include "DigestAuth.h"\nint main() { return 0; }\n' > "$D/t.cpp"
  if c++ -std=c++11 -Wall -Wextra -Werror -I"$D" -fsyntax-only "$D/t.cpp" > "$D/log" 2>&1; then got=ok; else got=refuse; fi
  if [ "$got" = "$want" ] && { [ "$got" = ok ] || grep -q "kKeyLen" "$D/log"; }; then
    echo "ok   kKeyLen $len ($got)"
  else
    echo "FAIL kKeyLen $len: wanted $want, got $got"
    head -5 "$D/log"
    fails=$((fails + 1))
  fi
}
try ok     32
try refuse 16
try refuse 24
try refuse 48
try refuse 64
if [ "$fails" = 0 ]; then
  echo "key length tests: $n cases, all as wanted"
  exit 0
fi
echo "key length tests: $fails of $n FAILED"
exit 1
