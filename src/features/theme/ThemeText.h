#pragma once
// The theme's messages stay in flash on the ESP8266, where a string literal
// would otherwise take RAM for good (#265). They are written as PSTR() and
// read with the _P functions only, which read plain RAM text too. Elsewhere
// PSTR() and the _P functions are the plain ones.
#include <cstring>
#include <string>
#ifdef ARDUINO
#include <pgmspace.h>
#else
// The host tests only. On the ESP8266 memcpy_P is a function, not a macro:
// an #ifndef there would turn it into plain memcpy, which faults on flash.
#ifndef PSTR
#define PSTR(s) (s)
#endif
#ifndef strlen_P
#define strlen_P strlen
#endif
#ifndef memcpy_P
#define memcpy_P memcpy
#endif
#endif

namespace smalltv {
// Defined in ThemeEngine.cpp. appendFlash() grows `to` in place: a temporary
// string takes 32 B more of the caller's stack frame.
void appendFlash(std::string& to, const char* text);
void assignFlash(std::string& to, const char* text);
std::string fromFlash(const char* text);
}
