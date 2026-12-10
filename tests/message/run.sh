#!/bin/sh
# Wrapping of screen messages (native) and a check that gfxMessage uses it.
set -eu
cd "$(dirname "$0")/../.."
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc tests/message/test_wrap.cpp -o /tmp/smalltv-message-tests
/tmp/smalltv-message-tests
c++ -std=c++11 -Wall -Wextra -Werror -g tests/message/test_wiring.cpp -o /tmp/smalltv-message-wiring
/tmp/smalltv-message-wiring
echo "message suite done"
