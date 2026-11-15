/**
 * @file sh1107_font.h
 * @brief Compact 5x7 bitmap font used by the SH1107 driver.
 *
 * ASCII printable range 0x20..0x7E. Each glyph is 5 bytes; byte N is column N
 * (left to right) and bit 0 of each byte is the TOP row of the glyph.
 */

#pragma once

#include <stdint.h>

#define SH1107_FONT_CHAR_W 5
#define SH1107_FONT_CHAR_H 7

/** 5x7 glyphs for ASCII 0x20..0x7E (index = c - 0x20). */
extern const uint8_t sh1107_font_5x7[95][5];
