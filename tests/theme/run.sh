#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
THEME_JSON_INCLUDE=.pio/libdeps/smalltv_esp32_8mb/ArduinoJson/src
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_engine.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-tests
/tmp/smalltv-theme-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_builtin.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-builtin-tests
/tmp/smalltv-theme-builtin-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_show_time.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-show-time-tests
/tmp/smalltv-theme-show-time-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_text_tokens.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-text-tokens-tests
/tmp/smalltv-theme-text-tokens-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_frame.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-frame-tests
/tmp/smalltv-theme-frame-tests
# Frame hashes recorded before the per-layer state was restructured (passes before and after).
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_state_frames.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-state-frames-tests
/tmp/smalltv-theme-state-frames-tests
# What a layer keeps while it runs: its own text and its own scroll schedule, found through a slot.
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_layer_state.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-layer-state-tests
/tmp/smalltv-theme-layer-state-tests
# How a text layer's string is built (#205, item 6): a label with no token is built once and holds exactly its text, a text with a token is built as before. 32-bit with double alignment (the allocations are counted by size).
c++ -m32 -malign-double -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_text_once.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-text-once-tests
/tmp/smalltv-theme-text-once-tests
# What a theme draws: hashes of the frames of 70 scenarios, recorded before the Layer record was made smaller (issue #183, pull request 3).
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_layer_frames.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-layer-frames-tests
/tmp/smalltv-theme-layer-frames-tests
# The Layer record: what a parsed layer keeps, in the form of the smaller record. 32-bit with double alignment, so sizeof() is the device's.
c++ -m32 -malign-double -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_layer_record.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-layer-record-tests
/tmp/smalltv-theme-layer-record-tests
# The guard of Fields::number(): a range that does not fit the narrow field is refused before it is stored (the test includes the parser's source).
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_number_guard.cpp -o /tmp/smalltv-theme-number-guard-tests
/tmp/smalltv-theme-number-guard-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -pthread -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_data.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-data-tests
/tmp/smalltv-theme-data-tests
# The device location in a data URL: the fill, the manifest rules, the status outcome.
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_location.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-location-tests
/tmp/smalltv-theme-location-tests
# The consent for the device location, per theme: the set of IDs, the hosts of a URL, the index line, the listing.
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_consent.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-consent-tests
/tmp/smalltv-theme-consent-tests
# The host the user approves is the host the device connects to: a "location" URL has no @ ? # \ { } [ ] before its first /, and the host shown is the one HTTPClient::begin() of the cores reads.
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_location_host.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-location-host-tests
/tmp/smalltv-theme-location-host-tests
# The allocator that holds a data reply's parse to a ceiling.
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_budget_allocator.cpp -o /tmp/smalltv-budget-allocator-tests
/tmp/smalltv-budget-allocator-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_package.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-package-tests
/tmp/smalltv-theme-package-tests
# One header slot per picture layer: the reads of a frame, the pixels, and that a slot is never used for another file.
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_slot_cache.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-slot-cache-tests
/tmp/smalltv-theme-slot-cache-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_font.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-font-tests
/tmp/smalltv-theme-font-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_font_review.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-font-review-tests
/tmp/smalltv-theme-font-review-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_font_review_example.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-font-review-example
/tmp/smalltv-theme-font-review-example
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_render.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-render-tests
/tmp/smalltv-theme-render-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -DEXPECT_DOUBLE_JSON=1 -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_validation.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-validation-tests
# Image rows blended in the reader, so render() holds no colour/alpha buffers.
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_blend_row.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-blend-row-tests
/tmp/smalltv-theme-blend-row-tests
sh tests/theme/check_render_stack.sh
# The size check at the end of ThemeEngine.h fires on a wrong number, and only on the device layout.
sh tests/theme/check_record_sizes.sh
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_language.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-language-tests
/tmp/smalltv-theme-language-tests
/tmp/smalltv-theme-validation-tests
# The same tests with floats, as the device parses numbers (ARDUINOJSON_USE_DOUBLE=0).
# EXPECT_FLOAT_JSON makes the build fail if that flag is missing.
c++ -std=c++11 -Wall -Wextra -Werror -g -DARDUINOJSON_USE_DOUBLE=0 -DEXPECT_FLOAT_JSON=1 -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_validation.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-validation-float-tests
/tmp/smalltv-theme-validation-float-tests
# The layer limit is 40 by default (THEME_MAX_LAYERS): the builds above, with no
# flag, hold exactly 40 layers and refuse 41 with the limit named, and a 40-layer
# theme renders. A build may set a lower limit: here the old release value, 32
# (-DTHEME_MAX_LAYERS=32), with the same tests. EXPECTED_MAX_LAYERS says what the
# test build must have, so a flag that does not reach the header fails the test.
# The object-file and stack checks are in check_layer_limit.sh.
c++ -std=c++11 -Wall -Wextra -Werror -g -DTHEME_MAX_LAYERS=32 -DEXPECTED_MAX_LAYERS=32 -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_validation.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-validation-32-tests
/tmp/smalltv-theme-validation-32-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -DTHEME_MAX_LAYERS=32 -DEXPECTED_MAX_LAYERS=32 -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_render.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-render-32-tests
/tmp/smalltv-theme-render-32-tests
sh tests/theme/check_layer_limit.sh 32
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" -I".pio/libdeps/smalltv_esp32_8mb/GFX Library for Arduino/src" tests/theme/check_example.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-example-check
/tmp/smalltv-theme-example-check examples/themes/pixel-room.stheme
/tmp/smalltv-theme-example-check examples/themes/terminal-ops.stheme
/tmp/smalltv-theme-example-check examples/themes/bebas-clock.stheme
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_catalog.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-catalog-tests
/tmp/smalltv-theme-catalog-tests
# The memory margin after a load: the pure check and the wiring of the device code.
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme tests/theme/test_margin.cpp -o /tmp/smalltv-margin-tests
/tmp/smalltv-margin-tests
# POST /api/themes/select answers for a failed load (#212): the sources are read (the handler cannot run on the host).
c++ -std=c++11 -Wall -Wextra -Werror -g tests/theme/test_select_wiring.cpp -o /tmp/smalltv-select-wiring-tests
/tmp/smalltv-select-wiring-tests
# The firmware's own ThemeMode, on the host, with a made-up clock, heap, file
# system and screen: the states a refusal and a reload go through (#132).
c++ -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -DSMALLTV_ESP8266 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -include tests/fuzz/shim/progmem.h -Itests/theme/modeshim -Itests/fuzz/shim -Isrc -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_mode_flow.cpp src/features/theme/ThemeMode.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-mode-flow-tests
/tmp/smalltv-mode-flow-tests
# 32-bit, so allocation sizes match the ESP8266, and a double aligned to 8 as
# there (-malign-double); the wraps let the test count ArduinoJson's malloc
# calls as well as operator new.
# A build without -malign-double must not compile: the test's static_assert
# says so. The pipe is intended: the compile must fail AND name the flag.
c++ -m32 -std=c++11 -fsyntax-only -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_memory.cpp 2>&1 | grep -q 'malign-double' || { echo "the memory test builds without -malign-double"; exit 1; }
c++ -m32 -malign-double -std=c++11 -Wall -Wextra -Werror -g -Isrc/features/theme -I"$THEME_JSON_INCLUDE" -Wl,--wrap=malloc,--wrap=free,--wrap=realloc tests/theme/test_memory.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-memory-tests
/tmp/smalltv-theme-memory-tests
# The same with the limit lowered to 32 (the old release value): the largest
# block stays in its budget, what one more layer costs stays in its bound, and
# the load peak is printed.
c++ -m32 -malign-double -std=c++11 -Wall -Wextra -Werror -g -DTHEME_MAX_LAYERS=32 -DEXPECTED_MAX_LAYERS=32 -Isrc/features/theme -I"$THEME_JSON_INCLUDE" -Wl,--wrap=malloc,--wrap=free,--wrap=realloc tests/theme/test_memory.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-memory-32-tests
/tmp/smalltv-theme-memory-32-tests
# The Wi-Fi reserve: the largest test package must leave less than the
# reserve, so it is refused. It was the 32 x 128 package (32 layers of 128
# characters), with the 31 x 128 one; since a layer's text, scroll schedule
# and box moved out of its state or got smaller (#183) those two leave a little
# more than the reserve at the high end of the model, so the package is now the
# one of 40 layers of 128 characters, which the default build (40 layers) loads
# (the generator takes 40 at most; the texts of that package end with a token
# since #205, see below). Since the heap buffers moved
# off the static RAM (#139, #141) the 32 x 65 package of the #132 report
# leaves about 8 KB and is let through (DeviceFreeLow in test_memory.cpp).
python3 tools/make_oom_theme.py /tmp/smalltv-oom-32x128.stheme 32 128
python3 tools/make_oom_theme.py /tmp/smalltv-oom-31x128.stheme 31 128
# A text with no token holds exactly its text since #205 (item 6), so 40 plain
# layers of 128 characters leave about 6.5 KB at the high end of the model, over
# the reserve: that package is let through (the plain one, written next to it).
# What is still the worst package is the same layers with a token at the end of
# each text ("{SS}", valid in spec 1): a text with a token grows in steps as it
# did, 128 characters hold 240 bytes. The package below is that one.
python3 tools/make_oom_theme.py /tmp/smalltv-oom-40x128-plain.stheme 40 128
python3 -c "
import json, sys
sys.path.insert(0, 'tools')
import make_oom_theme as m
manifest = m.manifest(40, 128)
for layer in manifest['layers']:
    layer['value'] = layer['value'][:124] + '{SS}'
open('/tmp/smalltv-oom-40x128.stheme', 'wb').write(m.pack([('theme.json', json.dumps(manifest, separators=(',', ':')).encode())]))"
/tmp/smalltv-theme-memory-tests --below-reserve /tmp/smalltv-oom-40x128.stheme
# The check before the engine builds a theme (#132): the estimate of what the
# engine adds, against what it adds, for the measurement series (26 x 12 up to
# 32 x 65, and 26 x 128 up to 32 x 128) and the bundled themes; the packages
# that leave under the reserve are refused, the light ones and the bundled
# themes are let through.
SERIES=""
for s in 26x12 32x12 32x20 32x28 32x36 32x40 32x50 32x55 32x60 32x64 32x65 26x128 28x128 31x128 32x128; do
  python3 tools/make_oom_theme.py /tmp/smalltv-oom-$s.stheme "${s%x*}" "${s#*x}" > /dev/null
  SERIES="$SERIES /tmp/smalltv-oom-$s.stheme"
done
BUNDLED="examples/themes/pixel-room.stheme examples/themes/live-status.stheme examples/themes/terminal-ops.stheme"
# What Package::load() answers (the verdict and the error text) for 126 made-up packages, pinned from the loader as it was
# before its per-layer checks became functions of their own; and that the bundled themes and this series load.
c++ -std=c++11 -Wall -Wextra -Werror -g -Itests/theme -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_package_verdicts.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-verdicts-tests
PINS="examples/themes/pixel-room.stheme=pixel-room examples/themes/live-status.stheme=live-status examples/themes/terminal-ops.stheme=terminal-ops examples/themes/bebas-clock.stheme=bebas-clock"
for s in $SERIES; do PINS="$PINS $s=oom-test"; done
/tmp/smalltv-theme-verdicts-tests $PINS
# Package::validate() (what install, select, the list and the grant use) against Package::load(): the same verdict and the same
# text, for the made-up packages, these files, and a sweep of cut and changed packages.
c++ -std=c++11 -Wall -Wextra -Werror -g -Itests/theme -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_validate_parity.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-validate-parity-tests
/tmp/smalltv-theme-validate-parity-tests $SERIES $BUNDLED examples/themes/bebas-clock.stheme
# Which code asks validate() and which asks load() (a check on the sources).
c++ -std=c++11 -Wall -Wextra -Werror -g tests/theme/test_validate_wiring.cpp -o /tmp/smalltv-theme-validate-wiring-tests
/tmp/smalltv-theme-validate-wiring-tests
# The heap of that check against the load's, in the ESP8266's charge for a block: one layer at a time, so a budget
# a little over what it needs (the load of the same package needs two to four times as much).
c++ -m32 -malign-double -std=c++11 -Wall -Wextra -Werror -g -Itests/theme -Isrc/features/theme -I"$THEME_JSON_INCLUDE" -Wl,--wrap=malloc,--wrap=free,--wrap=realloc tests/theme/test_validate_heap.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-validate-heap-tests
/tmp/smalltv-theme-validate-heap-tests /tmp/smalltv-oom-32x65.stheme=3584 /tmp/smalltv-oom-26x128.stheme=3584 /tmp/smalltv-oom-32x12.stheme=3328 /tmp/smalltv-oom-40x128.stheme=4096 \
  examples/themes/pixel-room.stheme=2560 examples/themes/live-status.stheme=3328 examples/themes/terminal-ops.stheme=2816 examples/themes/bebas-clock.stheme=2688 \
  "case:40 rectangles=3840" "case:36 show rules in 9 layers=4352" "case:40 texts of 128 characters=4096" "case:2 layers of 3 languages=2816" \
  "case:4 fonts=2560" "case:text with a font=2304" \
  "case:two data sources, none sends the location=2560" "case:one location source=2560" "case:a plain source, then a location source=2560" \
  "case:two location sources, two hosts=2560" "case:a host that comes again=3072" "case:four location sources, four hosts=3072" \
  "case:a location host of 96 bytes=2560"
# The check with every allocation of it failing in turn (select, the list, and load for comparison): the answer is a
# memory error that isMemoryError() knows, never "invalid package", and it is no worse than the load's.
c++ -m32 -std=c++11 -Wall -Wextra -Werror -g -DARDUINOJSON_USE_DOUBLE=0 -Itests/theme -Isrc/features/theme -I"$THEME_JSON_INCLUDE" -rdynamic -Wl,--wrap=malloc,--wrap=free,--wrap=realloc tests/theme/test_validate_oom.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-validate-oom-tests
/tmp/smalltv-theme-validate-oom-tests /tmp/smalltv-oom-32x12.stheme /tmp/smalltv-oom-32x65.stheme examples/themes/live-status.stheme examples/themes/bebas-clock.stheme \
  "case:text with a font" "case:36 show rules in 9 layers" "case:2 layers of 3 languages" "case:animation of 3 frames" \
  "case:one location source" "case:a host that comes again" "case:four location sources, four hosts" "case:two data sources, none sends the location"
/tmp/smalltv-theme-memory-tests --estimate $SERIES $BUNDLED
/tmp/smalltv-theme-memory-tests --refused /tmp/smalltv-oom-40x128.stheme
/tmp/smalltv-theme-memory-tests --accepted /tmp/smalltv-oom-26x12.stheme /tmp/smalltv-oom-32x12.stheme /tmp/smalltv-oom-32x20.stheme /tmp/smalltv-oom-32x65.stheme /tmp/smalltv-oom-26x128.stheme $BUNDLED
# The plain 40 x 128 package (no token in any text) is let through at the high end of the model since #205 (item 6): its texts hold their exact length, so the estimate is lower and the package leaves more than the reserve. At the low end it leaves a little less (5,000 B against 5,120 B) and is still refused, so this step is --accepted-high.
/tmp/smalltv-theme-memory-tests --accepted-high /tmp/smalltv-oom-40x128-plain.stheme
# The theme list and delete with a short heap (UP26): the 32 x 65, 26 x 128 and
# 32 x 12 packages from the series above, with the heap capped at what a device
# had free next to the running theme. Float JSON, as the device parses numbers.
c++ -m32 -std=c++11 -Wall -Wextra -Werror -g -DARDUINOJSON_USE_DOUBLE=0 -Isrc/features/theme -I"$THEME_JSON_INCLUDE" -Wl,--wrap=malloc,--wrap=free,--wrap=realloc tests/theme/test_load_oom.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-theme-load-oom-tests
/tmp/smalltv-theme-load-oom-tests
# The theme install (finishUpload in ThemeWeb.cpp) on the host, on a made-up web
# server and file system (tests/theme/webshim): the theme that the validation
# parses is freed before the rename, the index write and the reply (#205, item 5).
c++ -m32 -malign-double -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -DSMALLTV_ESP8266 -DSMALLTV_FAMILY_ESP8266 -DWITH_RAIN=0 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -include tests/fuzz/shim/progmem.h -Itests/theme/webshim -Itests/theme/modeshim -Itests/fuzz/shim -Isrc -Isrc/features/theme -I"$THEME_JSON_INCLUDE" -Wl,--wrap=malloc,--wrap=free,--wrap=realloc tests/theme/test_install_scope.cpp src/features/theme/ThemeWeb.cpp src/features/theme/ThemeMode.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-install-scope-tests
/tmp/smalltv-install-scope-tests
# The routes of the consent for the device location on the host (ThemeWeb.cpp): the hosts the page showed (409), a revoke that cannot be saved (500), and the factory reset switching every consent off.
c++ -m32 -malign-double -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -DSMALLTV_ESP8266 -DSMALLTV_FAMILY_ESP8266 -DWITH_RAIN=0 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -include tests/fuzz/shim/progmem.h -Itests/theme/webshim -Itests/theme/modeshim -Itests/fuzz/shim -Isrc -Isrc/features/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_location_route.cpp src/features/theme/ThemeWeb.cpp src/features/theme/ThemeMode.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-location-route-tests
/tmp/smalltv-location-route-tests
# The stack of the routes that check a package (the grant, POST /api/themes/location with "allow": true, #230, and the list, GET /api/themes) against the select's, from GCC's frame sizes, and the install and the delete against the depth they have: a whole package or an entry on the 4 KB loop stack.
sh tests/theme/check_grant_stack.sh
# The theme data fetch on the ESP8266 (ThemeDataClient.cpp): a reply that arrives in pieces, and the 3 s
# deadline over the headers. The real client code against a model of core 3.1.2, whose HTTPClient keeps
# client.clone() (tests/theme/netshim).
THEME_JSON_INCLUDE="$THEME_JSON_INCLUDE" sh tests/theme/run_data_client.sh
# That script run alone, with no include path and no .pio/libdeps: a clear message and a non-zero exit, not an empty -I.
sh tests/theme/check_data_client_include.sh
# The heap floor of install, select, the theme list and the grant of the device location (the follow-up of the review of
# #231): below it they answer 503 and change nothing; at it they work; a list with nothing to check is not refused, and
# a revoke of the location switch is not asked. The handlers run on the host.
c++ -m32 -malign-double -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -DSMALLTV_ESP8266 -DSMALLTV_FAMILY_ESP8266 -DWITH_RAIN=0 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -include tests/fuzz/shim/progmem.h -Itests/theme/webshim -Itests/theme/modeshim -Itests/fuzz/shim -Isrc -Isrc/features/theme -Itests/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_validate_floor.cpp src/features/theme/ThemeWeb.cpp src/features/theme/ThemeMode.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-validate-floor-tests
/tmp/smalltv-validate-floor-tests
# A font whose glyph advances cannot be read: the check says "fonts/<name>.stf: cannot read" (select and install answer 400 with it),
# and no single failing read of a package leaves a refusal with no text.
c++ -m32 -malign-double -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -DSMALLTV_ESP8266 -DSMALLTV_FAMILY_ESP8266 -DWITH_RAIN=0 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -include tests/fuzz/shim/progmem.h -Itests/theme/webshim -Itests/theme/modeshim -Itests/fuzz/shim -Isrc -Isrc/features/theme -Itests/theme -I"$THEME_JSON_INCLUDE" tests/theme/test_font_read.cpp src/features/theme/ThemeWeb.cpp src/features/theme/ThemeMode.cpp src/features/theme/ThemePackage.cpp src/features/theme/ThemeEngine.cpp -o /tmp/smalltv-font-read-tests
/tmp/smalltv-font-read-tests
