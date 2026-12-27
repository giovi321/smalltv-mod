#!/bin/sh
# The loop watch (src/LoopWatch.h): the restart decision, native, and a check
# that main.cpp, WebPortal.cpp and Platform.cpp are wired to it.
set -eu
cd "$(dirname "$0")/../.."
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc tests/loopwatch/test_loopwatch.cpp -o /tmp/smalltv-loopwatch-tests
/tmp/smalltv-loopwatch-tests
c++ -std=c++11 -Wall -Wextra -Werror -g tests/loopwatch/test_wiring.cpp -o /tmp/smalltv-loopwatch-wiring
/tmp/smalltv-loopwatch-wiring
echo "loop watch suite done"
