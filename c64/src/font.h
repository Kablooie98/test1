#ifndef FONT_H
#define FONT_H

#include <stdint.h>

// Initializes VIC-II Bank 0 custom 40-col font at $1800-$1FFF (copies ROM + patches Markdown glyphs)
// and unpacks the 64-col 5x8 and 80-col 4x8 pixel font tables.
void font_init(void);

// Switches VIC-II hardware between 40-column text mode (0) and 320x200 hi-res bitmap mode (!= 0)
void font_set_video_mode(uint8_t is_bitmap);

// Fast lookup table: standard ASCII (0x00..0x7F) -> VIC-II 40-col screen code
extern uint8_t ascii_to_scrcode[256];

// Fast 64-column 5x8 font scanline lookup tables (indexed by 7-bit ASCII 0..127).
// Each byte stores the 5-bit pixel row right-aligned in bits 4..0 (bit 4 = leftmost pixel).
extern uint8_t font5x8_r0[128];
extern uint8_t font5x8_r1[128];
extern uint8_t font5x8_r2[128];
extern uint8_t font5x8_r3[128];
extern uint8_t font5x8_r4[128];
extern uint8_t font5x8_r5[128];
extern uint8_t font5x8_r6[128];
extern uint8_t font5x8_r7[128];

// Fast 80-column 4x8 font scanline lookup tables (indexed by 7-bit ASCII 0..127).
// Each byte stores (nibble << 4) | nibble so left (0xF0) and right (0x0F) cells need zero bit-shifts!
extern uint8_t font4x8_r0[128];
extern uint8_t font4x8_r1[128];
extern uint8_t font4x8_r2[128];
extern uint8_t font4x8_r3[128];
extern uint8_t font4x8_r4[128];
extern uint8_t font4x8_r5[128];
extern uint8_t font4x8_r6[128];
extern uint8_t font4x8_r7[128];

// Converts a cc65 PETSCII string literal or char into standard ASCII (0x20..0x7E)
uint8_t petscii_to_ascii_char(uint8_t c);
void petscii_to_ascii_str(char *dst, const char *src, uint8_t max_len);

// Converts a C64 keyboard input character (from cgetc() in lowercase mode)
// or special Commodore-key shortcut into standard ASCII (0x20..0x7E) or control code.
// Returns 0 if not a printable ASCII character.
uint8_t petscii_key_to_ascii(uint8_t key);

#endif
