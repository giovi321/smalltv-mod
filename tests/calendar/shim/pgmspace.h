// Stand-in for the core's <pgmspace.h>: on the host, flash is plain memory.
#pragma once
#include <stdint.h>
#include <string.h>
#define PROGMEM
#define pgm_read_byte(p) (*(const uint8_t*)(p))
#define memcpy_P memcpy
#define snprintf_P snprintf
#ifndef PSTR
#define PSTR(s) (s)
#endif
