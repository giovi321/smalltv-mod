#!/bin/sh
# The touch button: its press detection (native) and a check that main.cpp
# reads the pad from the button task only.
set -eu
cd "$(dirname "$0")/../.."
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc tests/button/test_debounce.cpp -o /tmp/smalltv-button-tests
/tmp/smalltv-button-tests
c++ -std=c++11 -Wall -Wextra -Werror -g tests/button/test_wiring.cpp -o /tmp/smalltv-button-wiring
/tmp/smalltv-button-wiring
echo "button suite done"
