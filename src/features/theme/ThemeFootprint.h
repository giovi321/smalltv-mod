#pragma once
// How much heap the engine adds to a theme that was just parsed (issue #132).
// No Arduino code in here, so the host tests run it against the real engine
// (tests/theme/test_memory.cpp, "estimate").
//
// The parse leaves a Theme. Engine::setTheme() then builds one LayerState for
// every layer, one AssetSlot (20 bytes) for every image or animation layer,
// one string (24 bytes) for every text layer and one ScrollState (20 bytes) for
// every scrolling text layer, and the first update() expands the text of every
// text layer into its string, which grows on the heap past 15 characters. Together that is most of what a running theme
// holds, and the ESP8266 has no room to find out by trying: a theme that takes
// the heap under the Wi-Fi reserve (WifiReserve.h) can crash the device inside
// the SDK before any later check runs. So the firmware asks first
// (ThemeMargin.h, tooBigToBuild) and refuses a theme that would not fit.
//
// The estimate is an upper bound, and it is built to stay one:
//  - Allocations are charged as umm_malloc charges them: 4 bytes of header,
//    whole 8-byte blocks.
//  - A text with no "{" is copied as it is (expandTextWith() returns the value), so
//    one longer than 15 characters lives on the heap in a block of its length and
//    one byte: a 31-character text holds 32 bytes, a 61-character one 62.
//  - A text with a token longer than 15 characters lives on the heap in a std::string built
//    one character at a time, so its capacity grows in steps: 15, 30, 60, 120,
//    240. A 60-character text holds 61 bytes, a 61-character one 121: the
//    estimate takes the step, not the length. (A single append of more than 15
//    characters could land between two steps; the engine appends one
//    character, or a token's value of at most 13, at a time.)
//  - A token is counted at the longest text it can become at the first update:
//    {WEEKDAY} 13 characters, {MONTH} 10, {MON} and {WD} 4, a number 2 or 4, any
//    other token "--" (2). The longest of the layer's own text and its
//    translations counts, whatever language the device is set to.
//  - What it does NOT see: a fetched value or a "device." value that is longer
//    than "--" once it arrives. On a first load the values come after the
//    first frame; the check after the load (ThemeMargin.h, MarginWatch)
//    starts again when the first ones are applied, and is the net for those.
//    On a reload the engine still holds the values it kept (a release leaves its
//    list alone), so the first frame already holds them: the estimate does not
//    count them either, and the check after the load covers that case too. The
//    list itself, one block of the slots the theme can fill (ThemeMode::refreshData),
//    is not part of this estimate.
#include "ThemeEngine.h"
#include <cstddef>
#include <vector>

namespace smalltv {

// The bytes the heap takes for one allocation of `bytes` (umm_malloc: a 4-byte
// header, whole 8-byte blocks). The ESP8266 core charges small ones the same way.
constexpr size_t heapCharge(size_t bytes) { return (bytes + 4 + 7) / 8 * 8; }

// The capacity of a std::string that was built one character at a time up to
// `length` characters: 15 (inside the string itself), then doubling.
inline size_t textCapacity(size_t length) {
  size_t capacity = 15;
  while (capacity < length) capacity *= 2;
  return capacity;
}

// The most characters a {token} can become at the first update (see above).
// `key` is `length` characters of `value` from `begin`; nothing is copied, so
// the estimate allocates nothing while the heap is what it is asking about.
inline size_t tokenLength(const std::string& value, size_t begin, size_t length) {
  auto is = [&](const char* name) { return value.compare(begin, length, name) == 0; };
  if (is("YYYY") || is("MON") || is("WD")) return 4;
  if (is("WEEKDAY")) return 13;
  if (is("MONTH")) return 10;
  return 2;   // HH hh MM SS DD MO WW YY H AMPM, and "--" for everything else
}

// The most characters `value` can expand to at the first update.
inline size_t expandedLengthBound(const std::string& value) {
  size_t length = 0;
  for (size_t i = 0; i < value.size();) {
    if (value[i] != '{') {
      ++length;
      ++i;
      continue;
    }
    const size_t end = value.find('}', i);
    if (end == std::string::npos) {   // an open brace: the rest is copied as it is
      length += value.size() - i;
      break;
    }
    length += tokenLength(value, i + 1, end - i - 1);
    i = end + 1;
  }
  return length;
}

// What the heap takes for the string a text layer shows, when `value` is its text: nothing while the text fits the
// string itself (15 characters). A text with no "{" is copied as it is, so its string holds its length and one byte
// (one allocation); a text with a token is built one character at a time and holds the step (textCapacity()) its
// longest expansion reaches. Of a layer's translations the one that takes the most counts, whatever language is on.
inline size_t textHeapBytes(const std::string& value) {
  if (value.find('{') == std::string::npos) return value.size() > 15 ? heapCharge(value.size() + 1) : 0;
  const size_t longest = expandedLengthBound(value);
  return longest > 15 ? heapCharge(textCapacity(longest) + 1) : 0;
}

// What a BlockList of `count` elements takes when it was reserved for exactly
// that many (Engine::setTheme() does): a vector of blocks, and each block exactly
// as big as it is reserved (the last one holds what is left). An empty list takes nothing.
template <class T>
inline size_t blockListBytes(size_t count) {
  if (!count) return 0;
  constexpr size_t PerBlock = BlockList<T>::PerBlock;
  const size_t blocks = (count + PerBlock - 1) / PerBlock;
  size_t bytes = heapCharge(blocks * sizeof(std::vector<T>)) + count / PerBlock * heapCharge(PerBlock * sizeof(T));
  if (count % PerBlock) bytes += heapCharge(count % PerBlock * sizeof(T));
  return bytes;
}

// What the engine adds to `theme` (parsed, not yet given to the engine): the
// states of the layers in their blocks, the texts of the text layers and the
// schedules of the scrolling ones (a list each, with an entry only for those
// layers), the header slots of the picture layers (one block), the texts that
// outgrow a string's own room, and the dirty list of the first frame.
inline size_t engineBytes(const Theme& theme) {
  size_t bytes = 0;
  const size_t layers = theme.layers.size();
  // Engine::setTheme() makes one AssetSlot for each image or animation layer,
  // in one block of exactly that many. A text or shape layer has none.
  // It makes one string for each text layer and one ScrollState for each
  // text layer that scrolls, in a BlockList each.
  size_t pictures = 0, texts = 0, scrolling = 0;
  for (size_t i = 0; i < layers; ++i) {
    const Layer& layer = theme.layers[i];
    if (layer.type == LayerType::Image || layer.type == LayerType::Animation) ++pictures;
    if (layer.type == LayerType::Text) {
      ++texts;
      if (layer.scroll.enabled) ++scrolling;
    }
  }
  if (pictures) bytes += heapCharge(pictures * sizeof(AssetSlot));
  bytes += blockListBytes<LayerState>(layers) + blockListBytes<std::string>(texts) + blockListBytes<ScrollState>(scrolling);
  for (size_t i = 0; i < layers; ++i) {
    const Layer& layer = theme.layers[i];
    if (layer.type != LayerType::Text) continue;
    size_t most = textHeapBytes(layer.content);
    for (size_t t = 0; t < layer.translationCount; ++t) {
      const size_t other = textHeapBytes(theme.translations[layer.firstTranslation + t].text);
      if (other > most) most = other;
    }
    bytes += most;
  }
  return bytes + heapCharge(sizeof(Rect));   // update() returns the whole canvas as one rectangle
}

}  // namespace smalltv
