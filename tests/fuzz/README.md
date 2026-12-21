# Parser fuzzing

Packages, theme manifests and imported settings arrive from outside the device,
so they are treated as untrusted input. This harness feeds mutated copies of the
repository's own examples to those parsers, built for 32 bits (like the ESP8266)
with AddressSanitizer and UndefinedBehaviorSanitizer. The first memory error or
undefined behaviour aborts the run.

| Target | Entry point | Seeds |
|---|---|---|
| `package` | `Package::load()`, `row()`, `resolve()` (STH1 container, STI1 and STI2 images), then the engine and `render()` on whatever loads; `inspectInstalledTheme()`, and `grantVerdict()` of the consent for the device location, whose verdict must follow from the inspection | `examples/themes/*.stheme`, a small built-in package, each STI2 file in `tests/theme/sti/` in a spec 2 package |
| `manifest` | `parseTheme()` on a string and through the streaming `ManifestSource`, then the engine | `examples/themes/*/theme.json`, `corpus/manifest/` (`.json` files) |
| `meta` | `ThemeIndexReader` (the theme index, `/themes/.index`), then `copyThemeIndex()` as an install or delete runs it, whose output must read back as usable lines | `corpus/meta/` |
| `font` | the `package` entry points, on spec 2 packages with a package font (STF) and text layers that use it: anchors, scrolling, fetched values, the clock; mutants change the font's header and glyph records in place | `examples/themes/bebas-clock.stheme`, `corpus/font/stf2.stheme`, random fonts that pass the load checks |
| `import` | `deserializeJson()` + `settingsApplyJson()` as in `handleImport()`, then `settingsToJson()` and a second apply | `corpus/import/`, the device's own default export |
| `data` | `readDataValues()`: a theme data source's JSON reply (read in pieces through the device's reader, filter and parse budget; over 2,048 bytes is refused like the device) read through eight paths, half the cases with list indexes (a spec 2 source); a refused reply must add nothing | `corpus/data/` |
| `rain` | `rainDecodeToFs()`, the rain radar's PNG decoder (`fuzz_rain.cpp`, its own binary): every crop size, each input decoded twice over differently filled LZ windows, which must agree; a decode that succeeds must give 57,600 palette indices | `corpus/rain/`, synthetic tiles written by `make_rain_seeds.py` |
| `map` | `rainPackCheck()` and `rainPackHead()` (`src/features/rain/RainMapPack.h`), the check of the map file uploaded to `/api/rain/map` (`fuzz_map.cpp`, its own binary): each input in a block of exactly its length; the two checks must agree on the header, and an accepted file is walked again the way `RainMap.cpp` reads it, every ring and point inside the file and the box | built in: an island with a lake and a border, a box at the limits, an archipelago of 300 rings, an empty map |
| `digest` | `digestauth::check()` (`src/DigestAuth.h`, the web password's Digest login): any bytes as an Authorization header, at five clock times, on three paths and methods, in a block of exactly the input's length. A result other than "refused" needs a header that parses, and a "login ok" needs a valid nonce and the right response; every parsed field lies inside the input | `corpus/digest/` (`.txt`), plus nine built-in headers that the check accepts |

`src/Settings.cpp` is compiled as it is, as the ESP8266 target, against the
stand-in Arduino/ESP8266 headers in `shim/`. Nothing under `src/` is changed or
copied.

## Running

```
sh tests/fuzz/run.sh                    # 2000 mutants per target, seed 1
sh tests/fuzz/run.sh --iters 100000 --seed 7
sh tests/fuzz/run.sh --target import    # one target
```

It needs a 32-bit C++ toolchain (`g++-multilib`) and ArduinoJson; the include
path defaults to the one PlatformIO fetches, or set `THEME_JSON_INCLUDE`.

The mutants come from a fixed-seed generator: byte flips, truncation, extreme
integers written into any field, container and image headers whose lengths
disagree with the data, numbers in JSON replaced by 0, negative and huge values,
values swapped for other types, very long strings and deep nesting. For
packages the manifest and image fields are changed inside a container whose
lengths are rebuilt, so mutants get past the index checks and into the parsers.
The same seed and count always run the same cases.

When a case fails, the sanitizer report is printed and the input is saved as
`crash-<target>-<n>` next to the binary (`$FUZZ_OUT`, default
`/tmp/smalltv-fuzz`). Replay it with:

```
/tmp/smalltv-fuzz/fuzz_parsers --target package --repro /tmp/smalltv-fuzz/crash-package-1234
```

## libFuzzer

Optional, and not used by CI: `sh tests/fuzz/libfuzzer.sh <target> [libFuzzer args]`
builds one target with `clang -fsanitize=fuzzer,address,undefined`. Point it at
the example directories to start from the same seeds.
