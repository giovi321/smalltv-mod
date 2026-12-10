// Pulled into every file of the notification host test (-include): what the
// firmware gets from the core and the stand-in Arduino.h does not have.
// millis() is a clock the test moves by hand.
#pragma once
#include <algorithm>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
using std::max;
using std::min;

uint32_t millis();
