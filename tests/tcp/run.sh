#!/bin/sh
# Native test for the closed connections that lwIP keeps retransmitting
# (#254): the rule and the walk of src/TcpOrphans.h on a made-up pcb list, and
# checks on the sources that the TLS gate and loop() call it.
set -eu
cd "$(dirname "$0")/../.."
bin=$(mktemp /tmp/smalltv-tcp-tests.XXXXXX)
trap 'rm -f "$bin"' EXIT
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc tests/tcp/test_orphans.cpp -o "$bin"
"$bin"
echo "tcp tests: all passed"
