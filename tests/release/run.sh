#!/bin/sh
# Tests for the release of the running theme before a Wi-Fi scan: a check on
# the sources (WebPortal.cpp). Needs node; no libraries.
set -eu
cd "$(dirname "$0")/../.."
node tests/release/test_wiring.js
echo "release tests: all passed"
