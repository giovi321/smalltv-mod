#pragma once
#include "config.h"
#if WITH_THEME
#include "ThemeData.h"

// Starts one self-contained worker. The caller keeps at most one request alive.
bool startThemeDataFetch(const std::shared_ptr<smalltv::DataFetch>& request);
// How the fetches since boot ended (refused for memory, and the last one).
const smalltv::FetchStats& themeFetchStats();
// A fetch that ended before it reached the client (FetchStats outcome: 2 failed,
// 3 no location, 4 no consent). ThemeMode calls it when the URL could not be
// filled or the user has not allowed the theme to send the device location.
void themeFetchNote(int outcome);
#endif
