#pragma once
#include "config.h"
#if WITH_THEME
#include "ThemeData.h"

// Starts one self-contained worker. The caller keeps at most one request alive.
bool startThemeDataFetch(const std::shared_ptr<smalltv::DataFetch>& request);
// Would the heap gate of startThemeDataFetch still let a fetch through if `extra` more bytes were
// taken? ThemeMode asks it before it fills the URL of a "location" source, which holds a second copy
// of the URL for a moment, so that the fill stays inside what the gate checks.
bool themeFetchRoom(uint32_t extra);
// How the fetches since boot ended (refused for memory, and the last one).
const smalltv::FetchStats& themeFetchStats();
// A fetch that ended before it reached the client (FetchStats outcome: 2 failed,
// 3 no location, 4 no consent). ThemeMode calls it when the URL could not be
// filled or the user has not allowed the theme to send the device location.
void themeFetchNote(int outcome);
#endif
