// board_esp32c2.h — pin map + panel quirks for the ESP32-C2 (ESP8684) SmallTV
// knockoff. 1.54" 240x240 ST7789V IPS over SPI (routed through the GPIO matrix).
//
// Pin map taken from a community ESPHome config for this exact device and
// confirmed against the board photos (ESP8684 QFN + CH340C + AMS1117-3.3).
// Unlike the ESP8266, the C2's SPI can use arbitrary GPIOs, so SCLK/MOSI are
// passed explicitly to the display bus. CS is hardwired to GND on the panel.
#pragma once

// SMALLTV_C2_SDC2 (env:smalltv_c2_sdc2) is the other ESP8684 board, called
// "SDC2" after the file names its stock updater takes: a bare ESP8684H with
// no USB-serial chip, and the panel on other GPIOs (#173). Pins from the
// CAW Clock driver for that board, confirmed on an ESP8684H rev v2.0. The
// panel, colour order and backlight polarity are the same as below.
#if defined(SMALLTV_C2_SDC2)
#define TFT_SCLK    1
#define TFT_MOSI    2
#define TFT_DC      0
#define TFT_RST     3
#define TFT_BL      5   // backlight (PWM, active-low)
#else
#define TFT_SCLK    4
#define TFT_MOSI    6
#define TFT_DC      5
#define TFT_RST     1
#define TFT_BL     18   // backlight (PWM, active-low)
#endif
#define TFT_CS     -1   // CS tied to GND on the panel -> GFX_NOT_DEFINED

// Panel colour order: verified on-device as RGB. Setting the MADCTL BGR bit
// swaps red/blue on this panel (yellow renders as cyan), so leave it at 0.
#define TFT_BGR     0

// Backlight is active-low (community config uses inverted PWM). Runtime-overridable.
#define TFT_BL_DEFAULT_INVERTED true

// No ambient-light sensor populated on this board -> auto-brightness compiled out.
#define HAS_LDR     0
#define ADC_MAX  4095   // ESP32-C2 ADC is 12-bit (unused while HAS_LDR == 0)

// Warm night tint in the ST7789's digital gamma (WarmGamma.h): compiled out
// until it has run on this board's panel.
#define HAS_WARM_GAMMA 0
