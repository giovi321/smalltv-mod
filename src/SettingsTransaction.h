#pragma once
#include <memory>
#include <new>

// Apply a mutation atomically from the caller's perspective. A failed
// persistent write restores the exact live settings that preceded it, so a
// route that reports failure never leaves the in-memory `settings` object
// disagreeing with what is actually on disk.
//
// The copy of the previous settings lives on the heap, not on the stack: the
// ESP8266 Settings are over 1 KB, a quarter of its 4 KB loop stack, and the
// web handlers that call this already sit deep in that stack (#144). Without
// the heap for the copy nothing is applied and the save reports failure.
template <typename SettingsT, typename Apply, typename Save>
bool applyAndSaveSettings(SettingsT& settings, Apply apply, Save save) {
  const std::unique_ptr<SettingsT> previous(new (std::nothrow) SettingsT(settings));
  if (!previous) return false;
  apply(settings);
  if (save(settings)) return true;
  settings = *previous;
  return false;
}
