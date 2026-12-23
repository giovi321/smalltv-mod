#!/bin/sh
# Native test for the web server's route table (#254): the rules of
# src/RouteTable.h, and checks on WebPortal.cpp that the ESP8266 image
# registers one handler for the table.
set -eu
cd "$(dirname "$0")/../.."
bin=$(mktemp /tmp/smalltv-web-tests.XXXXXX)
trap 'rm -f "$bin"' EXIT
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc tests/web/test_routes.cpp -o "$bin"
"$bin"
echo "web tests: all passed"
