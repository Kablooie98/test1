#include "editor.h"
#include "font.h"
#include "reu.h"
#include "net_acia.h"
#include "disk.h"
#include <c64.h>
#include <conio.h>
#include <string.h>

#define SCREEN_MEM ((uint8_t *)0x0400)
#define COLOR_MEM  ((uint8_t *)0xD800)
#define BITMAP_MEM ((uint8_t *)0x2000)

#define VIEW_TOP_ROW 1
#define VIEW_BOT_ROW 23
#define VIEW_HEIGHT  23

// Precomputed row offsets (row * 40) to eliminate 16-bit multiplication on 6502
static const uint16_t row_offsets[25] = {
    0,   40,  80,  120, 160, 200, 240, 280, 320, 360,
    400, 440, 480, 520, 560, 600, 640, 680, 720, 760,
    800, 840, 880, 920, 960
};

// Precomputed bitmap row offsets (row * 320) for 80-column Hi-Res Bitmap mode at $2000
static const uint16_t bmp_row_offsets[25] = {
    0,    320,  640,  960,  1280, 1600, 1920, 2240, 2560, 2880,
    3200, 3520, 3840, 4160, 4480, 4800, 5120, 5440, 5760, 6080,
    6400, 6720, 7040, 7360, 7680
};

#define DISP_40 0
#define DISP_64 1
#define DISP_80 2

#ifdef DEFAULT_COLS_80
static uint8_t display_mode = DISP_80;
static uint8_t screen_cols  = 80;
#elif defined(DEFAULT_COLS_64)
static uint8_t display_mode = DISP_64;
static uint8_t screen_cols  = 64;
#else
static uint8_t display_mode = DISP_40;
static uint8_t screen_cols  = 40;
#endif

#define WRAP_NONE 0
#define WRAP_SOFT 1
#define WRAP_WORD 2

// A 254-char line on a 40-col screen spans at most 14 wrapped rows; 16 gives safe margin
#define MAX_WRAP_ROWS 16

static char current_filename[48] = "welcome.md";
static uint8_t doc_modified = 0;
static uint8_t top_bar_dirty = 1;
static char last_search[32] = "";
static uint8_t has_clipboard = 0;
#define REU_CLIP_OFFSET 0x3000

static void set_doc_modified(uint8_t val) {
    if (doc_modified != val) {
        doc_modified = val;
        top_bar_dirty = 1;
    }
}
static uint8_t wrap_mode = WRAP_NONE; // 0 = Horizontal Scroll, 1 = Soft Wrap, 2 = Word Wrap

static uint16_t cur_line = 0;
static uint8_t  cur_col  = 0;
static uint16_t view_top_line = 0;
static uint8_t  view_left_col = 0;

// Cached currently edited line in C64 RAM so keystrokes are zero-latency
static LineSlot active_slot;
static LineSlot scratch_slot;
static uint8_t  active_dirty = 0;

// Cached screen row layout for active_slot in Soft-Wrap / Word-Wrap Modes (F7):
// Eliminate full-screen redraws on every keystroke in wrap modes!
static uint8_t  wrap_cur_start_srow = 1; // Screen row (1..23) where cur_line begins
static uint8_t  wrap_cur_nrows      = 1; // How many screen rows cur_line currently spans
static uint8_t  active_wrap_starts[MAX_WRAP_ROWS + 1];
static uint8_t  scratch_wrap_starts[MAX_WRAP_ROWS + 1];

static char status_msg[81] = "F1:Load F2:Help F3:Save F5:Srv F7:Wrap";

static void flush_active_line(void) {
    if (active_dirty) {
        doc_write_line(cur_line, &active_slot);
        active_dirty = 0;
    }
}

static void load_active_line(void) {
    doc_read_line(cur_line, &active_slot);
    active_dirty = 0;
    if (cur_col > active_slot.len) {
        cur_col = active_slot.len;
    }
}

// Fast 4x8 pixel glyph draw at (row 0..24, col 0..79) in 80-column Hi-Res Bitmap mode
static void bmp_put_char(uint8_t row, uint8_t col, uint8_t asc, uint8_t rev, uint8_t color) {
    uint8_t cell = col >> 1;
    uint8_t *bmp = &BITMAP_MEM[bmp_row_offsets[row] + ((uint16_t)cell << 3)];
    uint8_t c = asc & 0x7F;

    SCREEN_MEM[row_offsets[row] + cell] = (uint8_t)((color << 4) | COLOR_BLACK);

    if ((col & 1) == 0) {
        uint8_t inv = rev ? 0xF0 : 0x00;
        bmp[0] = (bmp[0] & 0x0F) | ((font4x8_r0[c] & 0xF0) ^ inv);
        bmp[1] = (bmp[1] & 0x0F) | ((font4x8_r1[c] & 0xF0) ^ inv);
        bmp[2] = (bmp[2] & 0x0F) | ((font4x8_r2[c] & 0xF0) ^ inv);
        bmp[3] = (bmp[3] & 0x0F) | ((font4x8_r3[c] & 0xF0) ^ inv);
        bmp[4] = (bmp[4] & 0x0F) | ((font4x8_r4[c] & 0xF0) ^ inv);
        bmp[5] = (bmp[5] & 0x0F) | ((font4x8_r5[c] & 0xF0) ^ inv);
        bmp[6] = (bmp[6] & 0x0F) | ((font4x8_r6[c] & 0xF0) ^ inv);
        bmp[7] = (bmp[7] & 0x0F) | ((font4x8_r7[c] & 0xF0) ^ inv);
    } else {
        uint8_t inv = rev ? 0x0F : 0x00;
        bmp[0] = (bmp[0] & 0xF0) | ((font4x8_r0[c] & 0x0F) ^ inv);
        bmp[1] = (bmp[1] & 0xF0) | ((font4x8_r1[c] & 0x0F) ^ inv);
        bmp[2] = (bmp[2] & 0xF0) | ((font4x8_r2[c] & 0x0F) ^ inv);
        bmp[3] = (bmp[3] & 0xF0) | ((font4x8_r3[c] & 0x0F) ^ inv);
        bmp[4] = (bmp[4] & 0xF0) | ((font4x8_r4[c] & 0x0F) ^ inv);
        bmp[5] = (bmp[5] & 0xF0) | ((font4x8_r5[c] & 0x0F) ^ inv);
        bmp[6] = (bmp[6] & 0xF0) | ((font4x8_r6[c] & 0x0F) ^ inv);
        bmp[7] = (bmp[7] & 0xF0) | ((font4x8_r7[c] & 0x0F) ^ inv);
    }
}

// Fast 8-byte nibble XOR to toggle cursor highlight in 80-column mode (< 120 cycles!)
static void bmp_xor_cursor(uint8_t srow, uint8_t col, uint8_t color) {
    uint8_t cell = col >> 1;
    uint8_t *bmp = &BITMAP_MEM[bmp_row_offsets[srow] + ((uint16_t)cell << 3)];
    uint8_t mask = (col & 1) ? 0x0F : 0xF0;

    bmp[0] ^= mask;
    bmp[1] ^= mask;
    bmp[2] ^= mask;
    bmp[3] ^= mask;
    bmp[4] ^= mask;
    bmp[5] ^= mask;
    bmp[6] ^= mask;
    bmp[7] ^= mask;
    SCREEN_MEM[row_offsets[srow] + cell] = (uint8_t)((color << 4) | COLOR_BLACK);
}

// Lookup tables for 64-column 5x8 rendering (8 characters pack cleanly into 5 8-pixel cells)
static const uint8_t bmp64_c0_off[8] = { 0, 0, 1, 1, 2, 3, 3, 4 };
static const uint8_t bmp64_mask0[8]  = { 0xF8, 0x07, 0x3E, 0x01, 0x0F, 0x7C, 0x03, 0x1F };
static const uint8_t bmp64_mask1[8]  = { 0x00, 0xC0, 0x00, 0xF0, 0x80, 0x00, 0xE0, 0x00 };
static const uint8_t * const font5x8_rows[8] = {
    font5x8_r0, font5x8_r1, font5x8_r2, font5x8_r3,
    font5x8_r4, font5x8_r5, font5x8_r6, font5x8_r7
};

// Draws one 5x8 character at (row 0..24, col 0..63) in 64-column Hi-Res Bitmap mode
static void bmp64_put_char(uint8_t row, uint8_t col, uint8_t asc, uint8_t rev, uint8_t color) {
    uint8_t sub = col & 7;
    uint8_t g   = col >> 3;
    uint8_t cell = (uint8_t)((g << 2) + g + bmp64_c0_off[sub]);
    uint8_t *bmp = &BITMAP_MEM[bmp_row_offsets[row] + ((uint16_t)cell << 3)];
    uint8_t *scr = &SCREEN_MEM[row_offsets[row] + cell];
    uint8_t col_byte = (uint8_t)((color << 4) | COLOR_BLACK);
    uint8_t m0 = bmp64_mask0[sub];
    uint8_t im0 = (uint8_t)~m0;
    uint8_t m1 = bmp64_mask1[sub];
    uint8_t im1 = (uint8_t)~m1;
    uint8_t c = asc & 0x7F;
    uint8_t r;

    scr[0] = col_byte;
    if (m1) scr[1] = col_byte;

    for (r = 0; r < 8; ++r) {
        uint8_t p = font5x8_rows[r][c];
        uint8_t hi = 0;
        uint8_t lo = 0;
        if (rev) p ^= 0x1F;
        switch (sub) {
            case 0: hi = (uint8_t)(p << 3); break;
            case 1: hi = (uint8_t)(p >> 2); lo = (uint8_t)(p << 6); break;
            case 2: hi = (uint8_t)(p << 1); break;
            case 3: hi = (uint8_t)(p >> 4); lo = (uint8_t)(p << 4); break;
            case 4: hi = (uint8_t)(p >> 1); lo = (uint8_t)(p << 7); break;
            case 5: hi = (uint8_t)(p << 2); break;
            case 6: hi = (uint8_t)(p >> 3); lo = (uint8_t)(p << 5); break;
            case 7: hi = p; break;
        }
        bmp[r] = (bmp[r] & im0) | hi;
        if (m1) {
            bmp[8 + r] = (bmp[8 + r] & im1) | lo;
        }
    }
}

// Toggles 5x8 cursor highlight at (srow 0..24, col 0..63) in 64-column mode
static void bmp64_xor_cursor(uint8_t srow, uint8_t col, uint8_t color) {
    uint8_t sub = col & 7;
    uint8_t g   = col >> 3;
    uint8_t cell = (uint8_t)((g << 2) + g + bmp64_c0_off[sub]);
    uint8_t *bmp = &BITMAP_MEM[bmp_row_offsets[srow] + ((uint16_t)cell << 3)];
    uint8_t *scr = &SCREEN_MEM[row_offsets[srow] + cell];
    uint8_t col_byte = (uint8_t)((color << 4) | COLOR_BLACK);
    uint8_t m0 = bmp64_mask0[sub];
    uint8_t m1 = bmp64_mask1[sub];
    uint8_t r;

    scr[0] = col_byte;
    for (r = 0; r < 8; ++r) {
        bmp[r] ^= m0;
    }
    if (m1) {
        scr[1] = col_byte;
        for (r = 0; r < 8; ++r) {
            bmp[8 + r] ^= m1;
        }
    }
}

static void gfx_put_char(uint8_t row, uint8_t col, uint8_t asc, uint8_t rev, uint8_t color) {
    if (display_mode == DISP_64) {
        bmp64_put_char(row, col, asc, rev, color);
    } else {
        bmp_put_char(row, col, asc, rev, color);
    }
}

static void gfx_xor_cursor(uint8_t srow, uint8_t col, uint8_t color) {
    if (display_mode == DISP_64) {
        bmp64_xor_cursor(srow, col, color);
    } else {
        bmp_xor_cursor(srow, col, color);
    }
}

// Fast 6502 assembly renderer for 64-column 5x8 groups (8 chars -> 40 bytes of bitmap RAM)
extern void __fastcall__ bmp64_render_groups(uint8_t *bmp, const uint8_t *src, uint8_t avail);

// Renders a 64-column text row by packing 8 characters per 5 8x8 bitmap cells and bulk-clearing trailing spaces
static void bmp64_render_text_row(uint8_t srow, const uint8_t *src, uint8_t avail, uint8_t lcol, int8_t cursor_col) {
    uint8_t *bmp = &BITMAP_MEM[bmp_row_offsets[srow]];
    uint8_t *scr = &SCREEN_MEM[row_offsets[srow]];
    uint8_t col_byte = (uint8_t)((lcol << 4) | COLOR_BLACK);
    uint8_t groups;
    uint8_t used_cells;

    memset(scr, col_byte, 40);

    if (avail > 64) avail = 64;
    if (avail > 0) {
        bmp64_render_groups(bmp, src, avail);
    }

    groups = (uint8_t)((avail + 7) >> 3);
    used_cells = (uint8_t)((groups << 2) + groups);
    if (used_cells < 40) {
        memset(bmp + ((uint16_t)used_cells << 3), 0x00, (uint16_t)(40 - used_cells) << 3);
    }

    if (cursor_col >= 0 && (uint8_t)cursor_col < 64) {
        bmp64_xor_cursor(srow, (uint8_t)cursor_col, COLOR_LIGHTGREEN);
    }
}

// Fast 6502 assembly renderer for 80-column 4x8 cells (2 chars -> 8 bytes of bitmap RAM)
extern void __fastcall__ bmp80_render_cells(uint8_t *bmp, const uint8_t *src, uint8_t full_cells);

// Renders an 80-column text row by pairing 2 characters per 8x8 bitmap cell and bulk-clearing trailing spaces
static void bmp_render_text_row(uint8_t srow, const uint8_t *src, uint8_t avail, uint8_t lcol, int8_t cursor_col) {
    uint8_t *bmp = &BITMAP_MEM[bmp_row_offsets[srow]];
    uint8_t *scr = &SCREEN_MEM[row_offsets[srow]];
    uint8_t col_byte = (uint8_t)((lcol << 4) | COLOR_BLACK);
    uint8_t full_cells;

    memset(scr, col_byte, 40);

    if (avail > 80) avail = 80;
    full_cells = avail >> 1;

    if (full_cells > 0) {
        bmp80_render_cells(bmp, src, full_cells);
        bmp += (uint16_t)full_cells << 3;
        src += (uint8_t)(full_cells << 1);
    }

    if (avail & 1) {
        uint8_t cL = src[0] & 0x7F;
        bmp[0] = font4x8_r0[cL] & 0xF0;
        bmp[1] = font4x8_r1[cL] & 0xF0;
        bmp[2] = font4x8_r2[cL] & 0xF0;
        bmp[3] = font4x8_r3[cL] & 0xF0;
        bmp[4] = font4x8_r4[cL] & 0xF0;
        bmp[5] = font4x8_r5[cL] & 0xF0;
        bmp[6] = font4x8_r6[cL] & 0xF0;
        bmp[7] = font4x8_r7[cL] & 0xF0;
        bmp += 8;
        ++full_cells;
    }

    if (full_cells < 40) {
        memset(bmp, 0x00, (uint16_t)(40 - full_cells) << 3);
    }

    if (cursor_col >= 0 && (uint8_t)cursor_col < 80) {
        bmp_xor_cursor(srow, (uint8_t)cursor_col, COLOR_LIGHTGREEN);
    }
}

// Shared helper to write a PETSCII literal or pure ASCII string to Screen/Bitmap RAM at (row, col)
static void draw_text_at(uint8_t row, uint8_t col, const char *s, uint8_t rev, uint8_t color, uint8_t max_len, uint8_t is_petscii) {
    uint8_t i = 0;
    uint8_t max_w;
    if (col >= screen_cols) return;
    max_w = screen_cols - col;
    if (max_len < max_w) max_w = max_len;

    if (display_mode == DISP_40) {
        uint16_t offset = row_offsets[row] + col;
        uint8_t *scr = &SCREEN_MEM[offset];
        uint8_t *colp = &COLOR_MEM[offset];
        while (*s && i < max_w) {
            uint8_t asc = (uint8_t)*s++;
            uint8_t sc;
            if (is_petscii) asc = petscii_to_ascii_char(asc);
            sc = ascii_to_scrcode[asc];
            if (rev) sc |= 0x80;
            scr[i]  = sc;
            colp[i] = color;
            ++i;
        }
    } else {
        while (*s && i < max_w) {
            uint8_t asc = (uint8_t)*s++;
            if (is_petscii) asc = petscii_to_ascii_char(asc);
            gfx_put_char(row, col + i, asc, rev, color);
            ++i;
        }
    }
}

// Write a cc65 string literal (PETSCII) to Screen/Bitmap RAM at (row, col)
static void draw_str_at(uint8_t row, uint8_t col, const char *s, uint8_t rev, uint8_t color, uint8_t max_len) {
    draw_text_at(row, col, s, rev, color, max_len, 1);
}

// Write a pure ASCII string (e.g. filename or document text) to Screen/Bitmap RAM at (row, col)
static void draw_ascii_at(uint8_t row, uint8_t col, const char *s, uint8_t rev, uint8_t color, uint8_t max_len) {
    draw_text_at(row, col, s, rev, color, max_len, 0);
}

static void fill_row(uint8_t row, uint8_t scrcode, uint8_t color) {
    uint16_t offset = row_offsets[row];
    if (display_mode == DISP_40) {
        memset(&SCREEN_MEM[offset], scrcode, 40);
        memset(&COLOR_MEM[offset], color, 40);
    } else {
        uint8_t fill_byte = (scrcode & 0x80) ? 0xFF : 0x00;
        memset(&BITMAP_MEM[bmp_row_offsets[row]], fill_byte, 320);
        memset(&SCREEN_MEM[offset], (uint8_t)((color << 4) | COLOR_BLACK), 40);
    }
}

// Fast 4-digit and 3-digit reversed decimal pokes into Row 0 (eliminates snprintf!)
static void poke_rev_u16_4(uint8_t col, uint16_t val) {
    uint8_t d0 = 0x30, d1 = 0x30, d2 = 0x30, d3;
    while (val >= 1000) { val -= 1000; ++d0; }
    while (val >= 100)  { val -= 100;  ++d1; }
    while (val >= 10)   { val -= 10;   ++d2; }
    d3 = (uint8_t)(0x30 + (uint8_t)val);

    if (display_mode == DISP_40) {
        uint8_t *scr = &SCREEN_MEM[col];
        scr[0] = d0 | 0x80;
        scr[1] = d1 | 0x80;
        scr[2] = d2 | 0x80;
        scr[3] = d3 | 0x80;
    } else {
        gfx_put_char(0, col,     d0, 1, COLOR_LIGHTGREEN);
        gfx_put_char(0, col + 1, d1, 1, COLOR_LIGHTGREEN);
        gfx_put_char(0, col + 2, d2, 1, COLOR_LIGHTGREEN);
        gfx_put_char(0, col + 3, d3, 1, COLOR_LIGHTGREEN);
    }
}

static void poke_rev_u16_3(uint8_t col, uint16_t val) {
    uint8_t d0 = 0x30, d1 = 0x30, d2;
    while (val >= 100) { val -= 100; ++d0; }
    while (val >= 10)  { val -= 10;  ++d1; }
    d2 = (uint8_t)(0x30 + (uint8_t)val);

    if (display_mode == DISP_40) {
        uint8_t *scr = &SCREEN_MEM[col];
        scr[0] = d0 | 0x80;
        scr[1] = d1 | 0x80;
        scr[2] = d2 | 0x80;
    } else {
        gfx_put_char(0, col,     d0, 1, COLOR_LIGHTGREEN);
        gfx_put_char(0, col + 1, d1, 1, COLOR_LIGHTGREEN);
        gfx_put_char(0, col + 2, d2, 1, COLOR_LIGHTGREEN);
    }
}

// Fast incremental update of only the modified '*', line number, and col number on Row 0
static void update_top_bar_pos(void) {
    if (display_mode == DISP_40) {
        SCREEN_MEM[19] = (doc_modified ? 0x2A : 0x20) | 0x80; // '*' or ' '
        poke_rev_u16_4(23, cur_line + 1);
        poke_rev_u16_3(30, (uint16_t)cur_col + 1);
    } else if (display_mode == DISP_64) {
        bmp64_put_char(0, 29, doc_modified ? '*' : ' ', 1, COLOR_LIGHTGREEN);
        poke_rev_u16_4(35, cur_line + 1);
        poke_rev_u16_3(44, (uint16_t)cur_col + 1);
    } else {
        bmp_put_char(0, 39, doc_modified ? '*' : ' ', 1, COLOR_LIGHTGREEN);
        poke_rev_u16_4(46, cur_line + 1);
        poke_rev_u16_3(55, (uint16_t)cur_col + 1);
    }
}

// Full redraw of the top status bar (only needed when filename, net status, wrap mode, or video mode changes)
static void draw_top_bar_full(void) {
    const char *mode_short;
    const char *mode_long;
    if (wrap_mode == WRAP_SOFT) {
        mode_short = "SW";
        mode_long  = "[S-WRAP] ";
    } else if (wrap_mode == WRAP_WORD) {
        mode_short = "WW";
        mode_long  = "[W-WRAP] ";
    } else {
        mode_short = "SC";
        mode_long  = "[H-SCRL] ";
    }
    fill_row(0, 32 | 0x80, COLOR_LIGHTGREEN);
    if (display_mode == DISP_40) {
        draw_str_at(0, 0, "C64-MD ", 1, COLOR_LIGHTGREEN, 7);
        draw_ascii_at(0, 7, current_filename, 1, COLOR_LIGHTGREEN, 11);
        if (doc_modified) draw_str_at(0, 18, "*", 1, COLOR_LIGHTGREEN, 1);
        draw_str_at(0, 20, " L:0001 C:001 ", 1, COLOR_LIGHTGREEN, 14);
        draw_str_at(0, 34, net_connected ? "NET/" : "LOC/", 1, COLOR_LIGHTGREEN, 4);
        draw_str_at(0, 38, mode_short, 1, COLOR_LIGHTGREEN, 2);
    } else if (display_mode == DISP_64) {
        draw_str_at(0, 0, "C64-MD64 File: ", 1, COLOR_LIGHTGREEN, 15);
        draw_ascii_at(0, 15, current_filename, 1, COLOR_LIGHTGREEN, 13);
        if (doc_modified) draw_str_at(0, 28, "*", 1, COLOR_LIGHTGREEN, 1);
        draw_str_at(0, 30, "  Ln:0001 Col:001 ", 1, COLOR_LIGHTGREEN, 18);
        draw_str_at(0, 48, net_connected ? "[NET]  " : "[LOC]  ", 1, COLOR_LIGHTGREEN, 7);
        draw_str_at(0, 55, mode_long, 1, COLOR_LIGHTGREEN, 9);
    } else {
        draw_str_at(0, 0, "C64-MD (80-COL)  File: ", 1, COLOR_LIGHTGREEN, 23);
        draw_ascii_at(0, 23, current_filename, 1, COLOR_LIGHTGREEN, 15);
        if (doc_modified) draw_str_at(0, 38, "*", 1, COLOR_LIGHTGREEN, 1);
        draw_str_at(0, 40, "   Ln:0001 Col:001   ", 1, COLOR_LIGHTGREEN, 21);
        draw_str_at(0, 61, net_connected ? "[TCP-NET] " : "[LOCAL]   ", 1, COLOR_LIGHTGREEN, 10);
        draw_str_at(0, 71, mode_long, 1, COLOR_LIGHTGREEN, 9);
    }
    update_top_bar_pos();
    top_bar_dirty = 0;
}

static void draw_bottom_bar(void) {
    fill_row(24, 32 | 0x80, COLOR_GREEN);
    draw_str_at(24, 0, status_msg, 1, COLOR_GREEN, screen_cols);
}

void editor_set_status(const char *msg) {
    strncpy(status_msg, msg, 80);
    status_msg[80] = '\0';
    draw_bottom_bar();
}

void editor_show_progress(uint16_t cur, uint16_t total) {
    uint8_t col = (display_mode == DISP_40) ? 20 : ((display_mode == DISP_64) ? 48 : 61);
    poke_rev_u16_4(col, cur);
    if (display_mode == DISP_40) {
        SCREEN_MEM[24] = 0x2F | 0x80; // '/'
    } else {
        gfx_put_char(0, col + 4, '/', 1, COLOR_LIGHTGREEN);
    }
    poke_rev_u16_4(col + 5, total);
}

// Determines line color: Light Green (13) for Markdown headings (#), quotes (>), code fences (`), or list items (- / *)
static uint8_t get_line_color(const LineSlot *slot) {
    if (slot->len > 0) {
        uint8_t c0 = (uint8_t)slot->text[0];
        if (c0 == 0x23 || c0 == 0x3E || c0 == 0x60) { // '#', '>', '`'
            return COLOR_LIGHTGREEN;
        }
        if ((c0 == 0x2D || c0 == 0x2A) && slot->len > 1 && slot->text[1] == 0x20) { // '- ', '* '
            return COLOR_LIGHTGREEN;
        }
    }
    return COLOR_GREEN;
}

static uint8_t is_word_char(uint8_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// Computes per-character Obsidian Markdown inline colors for [start_col .. start_col + vis_len - 1]
// Bold (**..** / __..__): White; Italics (*..* / _.._): Cyan; Underline (<u>..</u>): Yellow
static uint8_t compute_vis_colors(const LineSlot *slot, uint8_t start_col, uint8_t vis_len, uint8_t base_col, uint8_t *vis_cols) {
    const uint8_t *txt = (const uint8_t *)slot->text;
    uint8_t len = slot->len;
    uint8_t end_col = start_col + vis_len;
    uint8_t has_inline = 0;
    uint8_t i = 0;

    if (vis_len == 0) return 0;
    memset(vis_cols, base_col, vis_len);

    while (i < len) {
        uint8_t c = txt[i];
        uint8_t span_end = 0;
        uint8_t span_col = base_col;
        uint8_t next_i = i + 1;

        if (c == '<' && i + 6 < len && (txt[i + 1] == 'u' || txt[i + 1] == 'U') && txt[i + 2] == '>') {
            uint8_t j;
            for (j = i + 3; j + 3 < len; ++j) {
                if (txt[j] == '<' && txt[j + 1] == '/' && (txt[j + 2] == 'u' || txt[j + 2] == 'U') && txt[j + 3] == '>') {
                    span_end = j + 3;
                    span_col = COLOR_YELLOW;
                    next_i = j + 4;
                    break;
                }
            }
        } else if ((c == '*' || c == '_') && i + 3 < len && txt[i + 1] == c) {
            uint8_t j;
            for (j = i + 2; j + 1 < len; ++j) {
                if (txt[j] == c && txt[j + 1] == c) {
                    span_end = j + 1;
                    span_col = COLOR_WHITE;
                    next_i = j + 2;
                    break;
                }
            }
        } else if ((c == '*' || c == '_') && i + 2 < len) {
            uint8_t ok = 1;
            if (i == 0 && txt[1] == ' ') ok = 0;
            if (c == '_' && i > 0 && is_word_char(txt[i - 1])) ok = 0;
            if (ok) {
                uint8_t j;
                for (j = i + 1; j < len; ++j) {
                    if (txt[j] == c) {
                        if (j + 1 < len && txt[j + 1] == c) {
                            ++j;
                            continue;
                        }
                        if (c == '_' && j + 1 < len && is_word_char(txt[j + 1])) continue;
                        span_end = j;
                        span_col = COLOR_CYAN;
                        next_i = j + 1;
                        break;
                    }
                }
            }
        }

        if (span_col != base_col) {
            uint8_t s = (i > start_col) ? i : start_col;
            uint8_t e = (span_end < end_col) ? (span_end + 1) : end_col;
            uint8_t k;
            for (k = s; k < e; ++k) {
                vis_cols[k - start_col] = span_col;
            }
            has_inline = 1;
        }
        i = next_i;
    }
    return has_inline;
}

static void render_slot_span(uint8_t srow, const LineSlot *slot, uint8_t sub_offset, uint8_t avail, int8_t cursor_col, uint8_t lcol) {
    uint8_t vis_cols[80];
    uint8_t vis_len = (avail > screen_cols) ? screen_cols : avail;
    uint8_t has_inline = compute_vis_colors(slot, sub_offset, vis_len, lcol, vis_cols);
    const uint8_t *src = (const uint8_t *)&slot->text[sub_offset];

    if (display_mode == DISP_40) {
        uint16_t roff = row_offsets[srow];
        uint8_t *scr  = &SCREEN_MEM[roff];
        uint8_t *colp = &COLOR_MEM[roff];
        uint8_t col;

        if (vis_len > 0) {
            memcpy(colp, vis_cols, vis_len);
        }
        if (vis_len < 40) {
            memset(&colp[vis_len], lcol, 40 - vis_len);
        }
        for (col = 0; col < vis_len; ++col) {
            scr[col] = ascii_to_scrcode[src[col]];
        }
        if (vis_len < 40) {
            memset(&scr[vis_len], 32, 40 - vis_len);
        }
        if (cursor_col >= 0 && (uint8_t)cursor_col < 40) {
            uint8_t cpos = (uint8_t)cursor_col;
            scr[cpos] ^= 0x80;
            colp[cpos] = COLOR_LIGHTGREEN;
        }
    } else {
        if (display_mode == DISP_64) {
            bmp64_render_text_row(srow, src, avail, lcol, cursor_col);
        } else {
            bmp_render_text_row(srow, src, avail, lcol, cursor_col);
        }
        if (has_inline) {
            uint8_t *scr = &SCREEN_MEM[row_offsets[srow]];
            uint8_t i;
            for (i = 0; i < vis_len; ++i) {
                if (vis_cols[i] != lcol && (int8_t)i != cursor_col) {
                    uint8_t cb = (uint8_t)((vis_cols[i] << 4) | COLOR_BLACK);
                    if (display_mode == DISP_80) {
                        scr[i >> 1] = cb;
                    } else {
                        uint8_t sub = i & 7;
                        uint8_t cell = (uint8_t)(((i >> 3) * 5) + bmp64_c0_off[sub]);
                        scr[cell] = cb;
                        if (bmp64_mask1[sub]) scr[cell + 1] = cb;
                    }
                }
            }
        }
    }
}

// Renders a single screen row (srow = 1..23) in horizontal-scroll mode for document line dline
static void render_single_row(uint8_t srow, uint16_t dline) {
    const LineSlot *slot;
    uint8_t lcol;
    uint8_t len;
    uint8_t avail;
    int8_t cpos = -1;

    if (srow < VIEW_TOP_ROW || srow > VIEW_BOT_ROW) return;

    if (dline >= num_lines) {
        fill_row(srow, 32, COLOR_GREEN);
        if (display_mode == DISP_40) {
            SCREEN_MEM[row_offsets[srow]] = ascii_to_scrcode[0x7E]; // '~'
        } else {
            gfx_put_char(srow, 0, 0x7E, 0, COLOR_GREEN); // ASCII '~'
        }
        return;
    }

    if (dline == cur_line) {
        slot = &active_slot;
    } else {
        doc_read_line(dline, &scratch_slot);
        slot = &scratch_slot;
    }

    lcol = get_line_color(slot);
    len = slot->len;
    avail = (view_left_col < len) ? (len - view_left_col) : 0;
    if (dline == cur_line && cur_col >= view_left_col) {
        uint8_t cp = cur_col - view_left_col;
        if (cp < screen_cols) cpos = (int8_t)cp;
    }
    render_slot_span(srow, slot, view_left_col, avail, cpos, lcol);
}

// Adjusts view_top_line and view_left_col so (cur_line, cur_col) is inside the viewport.
// Returns:
//   0 = viewport did not scroll
//   1 = scrolled down by exactly 1 line (in non-wrap mode)
//   2 = scrolled up by exactly 1 line (in non-wrap mode)
//   3 = full viewport redraw required
static uint8_t adjust_viewport(void) {
    uint16_t old_top = view_top_line;
    uint8_t  old_left = view_left_col;

    if (cur_line < view_top_line) {
        view_top_line = cur_line;
    } else if (cur_line >= view_top_line + VIEW_HEIGHT) {
        view_top_line = cur_line - VIEW_HEIGHT + 1;
    }

    if (!wrap_mode) {
        if (cur_col < view_left_col) {
            // Scroll left in 8-column steps to avoid scrolling on every single keystroke
            view_left_col = (cur_col >= 8) ? (cur_col - 8) : 0;
        } else if (cur_col >= view_left_col + screen_cols) {
            view_left_col = cur_col - screen_cols + 8;
        }
    } else {
        view_left_col = 0;
    }

    if (view_left_col != old_left) {
        return 3;
    }
    if (view_top_line == old_top) {
        return 0;
    }
    if (!wrap_mode) {
        if (view_top_line == old_top + 1) return 1;
        if (view_top_line + 1 == old_top) return 2;
    }
    return 3;
}

// Fast 1-row screen scroll (down=0: rows 2..23 -> 1..22; down=1: rows 1..22 -> 2..23)
static void scroll_screen_one(uint8_t down, uint8_t old_col) {
    uint8_t target_srow = down ? 1 : 23;
    uint16_t old_line   = down ? (cur_line + 1) : (cur_line - 1);
    uint16_t scr_src    = down ? 40 : 80;
    uint16_t scr_dst    = down ? 80 : 40;
    uint16_t bmp_src    = down ? 320 : 640;
    uint16_t bmp_dst    = down ? 640 : 320;

    // Un-highlight just the 1 cursor cell on the old edge row before shifting
    if (old_col >= view_left_col) {
        uint8_t old_x = old_col - view_left_col;
        if (old_x < screen_cols) {
            uint8_t lcol;
            doc_read_line(old_line, &scratch_slot);
            lcol = get_line_color(&scratch_slot);
            if (display_mode == DISP_40) {
                uint16_t roff = row_offsets[target_srow] + old_x;
                SCREEN_MEM[roff] ^= 0x80;
                COLOR_MEM[roff]   = lcol;
            } else {
                gfx_xor_cursor(target_srow, old_x, lcol);
            }
        }
    }

    if (display_mode == DISP_40) {
        memmove(&SCREEN_MEM[scr_dst], &SCREEN_MEM[scr_src], 22 * 40);
        memmove(&COLOR_MEM[scr_dst],  &COLOR_MEM[scr_src],  22 * 40);
    } else if (reu_present) {
        // Use 16MB REU Bank 0 ($0100..$1FFF) as a 1-byte/cycle DMA blitter (~15ms for 7,040 bytes!)
        reu_stash(&BITMAP_MEM[bmp_src], 0, 0x0500, 22 * 320);
        reu_fetch(&BITMAP_MEM[bmp_dst], 0, 0x0500, 22 * 320);
        reu_stash(&SCREEN_MEM[scr_src], 0, 0x0100, 22 * 40);
        reu_fetch(&SCREEN_MEM[scr_dst], 0, 0x0100, 22 * 40);
    } else {
        memmove(&BITMAP_MEM[bmp_dst], &BITMAP_MEM[bmp_src], 22 * 320);
        memmove(&SCREEN_MEM[scr_dst], &SCREEN_MEM[scr_src], 22 * 40);
    }
    render_single_row(target_srow, cur_line);
    update_top_bar_pos();
}

// Fast division/modulo by screen_cols (40 or 80) for uint8_t (0..254) using subtraction (< 30 cycles on 6502!)
static uint8_t divmod_cols(uint8_t val, uint8_t *rem_out) {
    uint8_t q = 0;
    uint8_t w = screen_cols;
    while (val >= w) {
        val -= w;
        ++q;
    }
    *rem_out = val;
    return q;
}

// Computes wrapped row start offsets into `starts[0..nrows]` for `slot` in Soft-Wrap or Word-Wrap mode.
// Each row r (0 .. nrows-1) displays slot->text[starts[r] .. starts[r+1] - 1] (length <= screen_cols).
// If `is_active` is 1, `cur_col == len`, and the final text row has exact length `screen_cols`,
// appends an empty trailing cursor row so the end-of-line cursor has a cell at col 0 of the next row.
static uint8_t layout_line_wraps(const LineSlot *slot, uint8_t is_active, uint8_t *starts) {
    uint8_t len = slot->len;
    uint8_t w = screen_cols;
    uint8_t pos = 0;
    uint8_t nrows = 0;
    const uint8_t *txt = (const uint8_t *)slot->text;

    starts[0] = 0;
    if (len == 0) {
        starts[1] = 0;
        return 1;
    }

    while (pos < len && nrows < MAX_WRAP_ROWS - 1) {
        uint8_t rem = len - pos;
        uint8_t next_pos;
        if (rem <= w) {
            next_pos = len;
        } else if (wrap_mode == WRAP_WORD) {
            uint8_t i = pos + w;
            next_pos = i; // Hard-wrap fallback if a single word exceeds screen_cols
            while (i > pos) {
                uint8_t c;
                --i;
                c = txt[i];
                if (c == ' ' || c == '\t') {
                    next_pos = i + 1;
                    break;
                }
            }
        } else {
            next_pos = pos + w;
        }
        ++nrows;
        starts[nrows] = next_pos;
        pos = next_pos;
    }

    if (is_active && cur_col == len && (uint8_t)(len - starts[nrows - 1]) == w && nrows < MAX_WRAP_ROWS) {
        ++nrows;
        starts[nrows] = len;
    }
    return nrows;
}

// Fast row count for an inactive line in Soft-Wrap or Word-Wrap mode (avoids 256-byte REU fetch when len <= screen_cols)
static uint8_t count_inactive_wrap_rows(uint16_t dline) {
    uint8_t len = doc_read_line_len(dline);
    if (len <= screen_cols) {
        return 1;
    }
    if (wrap_mode == WRAP_SOFT) {
        uint8_t rem;
        return divmod_cols(len - 1, &rem) + 1;
    }
    doc_read_line(dline, &scratch_slot);
    return layout_line_wraps(&scratch_slot, 0, scratch_wrap_starts);
}

// Finds which wrapped sub-row (0 .. nrows-1) owns character column `col` (0 .. len) and its visual X offset
static uint8_t find_wrap_pos(uint8_t col, const uint8_t *starts, uint8_t nrows, uint8_t *rem_out) {
    uint8_t r = 0;
    while (r + 1 < nrows && col >= starts[r + 1]) {
        ++r;
    }
    *rem_out = col - starts[r];
    return r;
}

// Renders one wrapped span (`sub_offset`, `chunk_len`) of `slot` onto screen row `srow`
static void render_wrap_chunk(uint8_t srow, const LineSlot *slot, uint8_t sub_offset, uint8_t chunk_len, int8_t cursor_col, uint8_t lcol) {
    if (srow < VIEW_TOP_ROW || srow > VIEW_BOT_ROW) return;
    render_slot_span(srow, slot, sub_offset, chunk_len, cursor_col, lcol);
}

// Renders all visible wrapped rows of `slot` starting at `start_srow` using precomputed `starts[0..nrows]`
static void render_wrapped_slot(uint8_t start_srow, const LineSlot *slot, const uint8_t *starts, uint8_t nrows, uint8_t is_active) {
    uint8_t lcol = get_line_color(slot);
    uint8_t cur_r = 0xFF;
    uint8_t cur_x = 0;
    uint8_t r;

    if (is_active) {
        cur_r = find_wrap_pos(cur_col, starts, nrows, &cur_x);
    }

    for (r = 0; r < nrows; ++r) {
        uint8_t srow = start_srow + r;
        uint8_t sub_off;
        uint8_t chunk_len;
        int8_t cpos;
        if (srow > VIEW_BOT_ROW) break;
        sub_off   = starts[r];
        chunk_len = starts[r + 1] - sub_off;
        cpos      = (r == cur_r) ? (int8_t)cur_x : -1;
        render_wrap_chunk(srow, slot, sub_off, chunk_len, cpos, lcol);
    }
}

// Ensures view_top_line in Soft-Wrap / Word-Wrap Mode is positioned so cur_line (and all of its wrapped rows)
// fits completely within the 23-row viewport without any recursion!
static void adjust_wrap_viewport(void) {
    uint8_t total_rows;
    uint16_t dline;

    view_left_col = 0;
    if (cur_line < view_top_line) {
        view_top_line = cur_line;
        return;
    }
    if (cur_line >= view_top_line + VIEW_HEIGHT) {
        view_top_line = cur_line - VIEW_HEIGHT + 1;
    }

    // Walk backwards from cur_line down to view_top_line
    total_rows = layout_line_wraps(&active_slot, 1, active_wrap_starts);
    dline = cur_line;
    while (dline > view_top_line) {
        uint8_t r;
        --dline;
        r = count_inactive_wrap_rows(dline);
        if ((uint8_t)(total_rows + r) > VIEW_HEIGHT) {
            view_top_line = dline + 1;
            return;
        }
        total_rows += r;
    }
}

static void render_viewport(void) {
    uint8_t srow = VIEW_TOP_ROW;
    uint16_t dline;

    if (!wrap_mode) {
        (void)adjust_viewport();
        dline = view_top_line;
        for (srow = VIEW_TOP_ROW; srow <= VIEW_BOT_ROW; ++srow, ++dline) {
            render_single_row(srow, dline);
        }
    } else {
        adjust_wrap_viewport();
        dline = view_top_line;
        wrap_cur_start_srow = 0;
        wrap_cur_nrows = 1;

        while (srow <= VIEW_BOT_ROW) {
            const LineSlot *slot;
            uint8_t *starts;
            uint8_t is_act;
            uint8_t nrows;

            if (dline >= num_lines) {
                fill_row(srow, 32, COLOR_GREEN);
                if (display_mode == DISP_40) {
                    SCREEN_MEM[row_offsets[srow]] = ascii_to_scrcode[0x7E]; // '~'
                } else {
                    gfx_put_char(srow, 0, 0x7E, 0, COLOR_GREEN); // ASCII '~'
                }
                ++srow;
                continue;
            }

            if (dline == cur_line) {
                slot   = &active_slot;
                starts = active_wrap_starts;
                is_act = 1;
                wrap_cur_start_srow = srow;
            } else {
                doc_read_line(dline, &scratch_slot);
                slot   = &scratch_slot;
                starts = scratch_wrap_starts;
                is_act = 0;
            }

            nrows = layout_line_wraps(slot, is_act, starts);
            if (is_act) {
                wrap_cur_nrows = nrows;
            }

            render_wrapped_slot(srow, slot, starts, nrows, is_act);
            srow += nrows;
            ++dline;
        }
    }

    if (top_bar_dirty) {
        draw_top_bar_full();
    } else {
        update_top_bar_pos();
    }
}

// Fast update when only the current line (or cursor horizontally on current line) changed!
static void refresh_active_line(void) {
    uint8_t scroll_res = adjust_viewport();
    if (scroll_res != 0) {
        render_viewport();
        return;
    }
    if (!wrap_mode) {
        uint8_t srow = (uint8_t)(VIEW_TOP_ROW + (cur_line - view_top_line));
        render_single_row(srow, cur_line);
        update_top_bar_pos();
    } else {
        uint8_t new_nrows = layout_line_wraps(&active_slot, 1, active_wrap_starts);
        // If the number of wrapped screen rows for this line changed,
        // or the wrapped line reaches the bottom edge of the screen, do a full viewport redraw.
        if (new_nrows != wrap_cur_nrows || wrap_cur_start_srow == 0 ||
            (wrap_cur_start_srow + new_nrows - 1) > VIEW_BOT_ROW) {
            render_viewport();
        } else {
            render_wrapped_slot(wrap_cur_start_srow, &active_slot, active_wrap_starts, new_nrows, 1);
            update_top_bar_pos();
        }
    }
}

// Ultra-fast update when cursor moves horizontally on the same line without scrolling
static void move_cursor_horiz_fast(uint8_t old_col, uint8_t new_col) {
    uint8_t scroll_res;
    cur_col = new_col;
    scroll_res = adjust_viewport();
    if (scroll_res != 0) {
        render_viewport();
        return;
    }
    if (!wrap_mode) {
        uint8_t srow = (uint8_t)(VIEW_TOP_ROW + (cur_line - view_top_line));
        uint8_t lcol = get_line_color(&active_slot);
        uint8_t old_x = old_col - view_left_col;
        uint8_t new_x = new_col - view_left_col;

        if (display_mode == DISP_40) {
            uint16_t roff = row_offsets[srow];
            SCREEN_MEM[roff + old_x] ^= 0x80;
            COLOR_MEM[roff + old_x]   = lcol;

            SCREEN_MEM[roff + new_x] ^= 0x80;
            COLOR_MEM[roff + new_x]   = COLOR_LIGHTGREEN;
        } else {
            gfx_xor_cursor(srow, old_x, lcol);
            gfx_xor_cursor(srow, new_x, COLOR_LIGHTGREEN);
        }

        update_top_bar_pos();
    } else {
        uint8_t new_nrows = layout_line_wraps(&active_slot, 1, active_wrap_starts);
        if (new_nrows != wrap_cur_nrows || wrap_cur_start_srow == 0 ||
            (wrap_cur_start_srow + new_nrows - 1) > VIEW_BOT_ROW) {
            render_viewport();
        } else {
            uint8_t old_rem, new_rem;
            uint8_t old_r = find_wrap_pos(old_col, active_wrap_starts, new_nrows, &old_rem);
            uint8_t new_r = find_wrap_pos(new_col, active_wrap_starts, new_nrows, &new_rem);
            uint8_t lcol = get_line_color(&active_slot);

            if (display_mode == DISP_40) {
                uint16_t old_off = row_offsets[wrap_cur_start_srow + old_r] + old_rem;
                uint16_t new_off = row_offsets[wrap_cur_start_srow + new_r] + new_rem;

                SCREEN_MEM[old_off] ^= 0x80;
                COLOR_MEM[old_off]   = lcol;

                SCREEN_MEM[new_off] ^= 0x80;
                COLOR_MEM[new_off]   = COLOR_LIGHTGREEN;
            } else {
                gfx_xor_cursor(wrap_cur_start_srow + old_r, old_rem, lcol);
                gfx_xor_cursor(wrap_cur_start_srow + new_r, new_rem, COLOR_LIGHTGREEN);
            }

            update_top_bar_pos();
        }
    }
}

// Fast update when cursor moves vertically from old_line to cur_line
static void move_cursor_vert_fast(uint16_t old_line, uint8_t old_col) {
    uint8_t scroll_res = adjust_viewport();
    if (scroll_res == 3) {
        render_viewport();
    } else if (!wrap_mode) {
        if (scroll_res == 1) {
            scroll_screen_one(0, old_col);
        } else if (scroll_res == 2) {
            scroll_screen_one(1, old_col);
        } else {
            uint8_t old_srow = (uint8_t)(VIEW_TOP_ROW + (old_line - view_top_line));
            uint8_t new_srow = (uint8_t)(VIEW_TOP_ROW + (cur_line - view_top_line));
            render_single_row(old_srow, old_line);
            render_single_row(new_srow, cur_line);
            update_top_bar_pos();
        }
    } else {
        // In Soft-Wrap / Word-Wrap Mode, if moving up/down by 1 line stays within the visible rows
        // and neither line changes its wrapped row count, redraw JUST those two lines in place!
        uint8_t old_inactive_nrows;
        doc_read_line(old_line, &scratch_slot);
        old_inactive_nrows = layout_line_wraps(&scratch_slot, 0, scratch_wrap_starts);
        if (wrap_cur_start_srow != 0 &&
            (wrap_cur_start_srow + wrap_cur_nrows - 1) <= VIEW_BOT_ROW &&
            old_inactive_nrows == wrap_cur_nrows) {

            if (cur_line == old_line + 1) {
                uint8_t next_start = wrap_cur_start_srow + wrap_cur_nrows;
                uint8_t next_inactive_nrows = layout_line_wraps(&active_slot, 0, active_wrap_starts);
                uint8_t next_nrows          = layout_line_wraps(&active_slot, 1, active_wrap_starts);
                if (next_nrows == next_inactive_nrows &&
                    (next_start + next_nrows - 1) <= VIEW_BOT_ROW) {
                    render_wrapped_slot(wrap_cur_start_srow, &scratch_slot, scratch_wrap_starts, wrap_cur_nrows, 0);
                    wrap_cur_start_srow = next_start;
                    wrap_cur_nrows      = next_nrows;
                    render_wrapped_slot(wrap_cur_start_srow, &active_slot, active_wrap_starts, next_nrows, 1);
                    update_top_bar_pos();
                    return;
                }
            } else if (old_line == cur_line + 1) {
                uint8_t prev_inactive_nrows = layout_line_wraps(&active_slot, 0, active_wrap_starts);
                uint8_t prev_nrows          = layout_line_wraps(&active_slot, 1, active_wrap_starts);
                if (prev_nrows == prev_inactive_nrows &&
                    wrap_cur_start_srow > prev_nrows) {
                    render_wrapped_slot(wrap_cur_start_srow, &scratch_slot, scratch_wrap_starts, wrap_cur_nrows, 0);
                    wrap_cur_start_srow -= prev_nrows;
                    wrap_cur_nrows       = prev_nrows;
                    render_wrapped_slot(wrap_cur_start_srow, &active_slot, active_wrap_starts, prev_nrows, 1);
                    update_top_bar_pos();
                    return;
                }
            }
        }
        render_viewport();
    }
}

// Prompt user for a single string on the bottom bar (returns 1 if confirmed with RETURN, 0 if aborted)
static uint8_t prompt_input(const char *prompt, char *io_buf, uint8_t max_len) {
    uint8_t len = (uint8_t)strlen(io_buf);
    uint8_t p_len = (uint8_t)strlen(prompt);
    uint8_t avail_w = (screen_cols > p_len + 1) ? (uint8_t)(screen_cols - p_len - 1) : 1;

    while (1) {
        uint8_t k, ascii;
        uint8_t start_idx = (len > avail_w) ? (uint8_t)(len - avail_w) : 0;
        uint8_t vis_len   = len - start_idx;
        fill_row(24, 32 | 0x80, COLOR_LIGHTGREEN);
        draw_str_at(24, 0, prompt, 1, COLOR_LIGHTGREEN, p_len);
        draw_ascii_at(24, p_len, &io_buf[start_idx], 1, COLOR_LIGHTGREEN, vis_len);
        if (p_len + vis_len < screen_cols) {
            if (display_mode == DISP_40) {
                SCREEN_MEM[24 * 40 + p_len + vis_len] = 32;
            } else {
                gfx_put_char(24, p_len + vis_len, ' ', 0, COLOR_LIGHTGREEN);
            }
        }

        k = cgetc();
        if (k == 0x0D) { // RETURN
            draw_bottom_bar();
            return (len > 0) ? 1 : 0;
        }
        if (k == 0x03 || k == 0x1B) { // RUN/STOP or ESC
            draw_bottom_bar();
            return 0;
        }
        if (k == 0x14 || k == 0x92) { // DEL (Backspace) or Forward Delete
            if (len > 0) {
                --len;
                io_buf[len] = '\0';
            }
            continue;
        }
        ascii = petscii_key_to_ascii(k);
        if (ascii >= 0x20 && ascii <= 0x7E && len < max_len - 1) {
            io_buf[len++] = (char)ascii;
            io_buf[len] = '\0';
        }
    }
}

static void insert_char(char ch) {
    uint8_t i;
    if (active_slot.len >= MAX_LINE_LEN) {
        editor_set_status("Line full (254 chars max)");
        return;
    }
    for (i = active_slot.len; i > cur_col; --i) {
        active_slot.text[i] = active_slot.text[i - 1];
    }
    active_slot.text[cur_col] = ch;
    ++active_slot.len;
    ++cur_col;
    active_dirty = 1;
    doc_modified = 1;
    refresh_active_line();
}

static void handle_backspace(void) {
    uint8_t i;
    if (cur_col > 0) {
        for (i = cur_col - 1; i < active_slot.len - 1; ++i) {
            active_slot.text[i] = active_slot.text[i + 1];
        }
        --active_slot.len;
        --cur_col;
        active_dirty = 1;
        set_doc_modified(1);
        refresh_active_line();
    } else if (cur_line > 0) {
        // Join with previous line (preserving any overflow beyond MAX_LINE_LEN on cur_line)
        uint8_t copy_len;
        uint8_t prev_old_len;
        flush_active_line();
        doc_read_line(cur_line - 1, &scratch_slot);
        prev_old_len = scratch_slot.len;
        if (prev_old_len >= MAX_LINE_LEN) {
            --cur_line;
            load_active_line();
            cur_col = active_slot.len;
            render_viewport();
            return;
        }
        copy_len = active_slot.len;
        if ((uint16_t)prev_old_len + copy_len > MAX_LINE_LEN) {
            copy_len = MAX_LINE_LEN - prev_old_len;
        }
        if (copy_len > 0) {
            memcpy(&scratch_slot.text[prev_old_len], active_slot.text, copy_len);
            scratch_slot.len = prev_old_len + copy_len;
        }
        doc_write_line(cur_line - 1, &scratch_slot);
        if (copy_len < active_slot.len) {
            uint8_t rem_len = active_slot.len - copy_len;
            memmove(active_slot.text, &active_slot.text[copy_len], rem_len);
            active_slot.len = rem_len;
            doc_write_line(cur_line, &active_slot);
        } else {
            doc_delete_line(cur_line);
        }
        --cur_line;
        load_active_line();
        cur_col = prev_old_len;
        set_doc_modified(1);
        render_viewport();
    }
}

static void handle_delete(void) {
    uint8_t i;
    if (cur_col < active_slot.len) {
        for (i = cur_col; i < active_slot.len - 1; ++i) {
            active_slot.text[i] = active_slot.text[i + 1];
        }
        --active_slot.len;
        active_dirty = 1;
        set_doc_modified(1);
        refresh_active_line();
    } else if (cur_line + 1 < num_lines) {
        // Forward-delete at end of line: pull text from cur_line + 1 onto cur_line
        uint8_t avail;
        uint8_t copy_len;
        doc_read_line(cur_line + 1, &scratch_slot);
        if (scratch_slot.len == 0) {
            flush_active_line();
            doc_delete_line(cur_line + 1);
            set_doc_modified(1);
            render_viewport();
            return;
        }
        avail = MAX_LINE_LEN - active_slot.len;
        if (avail == 0) {
            editor_set_status("Line full (254 chars max)");
            return;
        }
        copy_len = scratch_slot.len;
        if (copy_len > avail) {
            copy_len = avail;
        }
        memcpy(&active_slot.text[active_slot.len], scratch_slot.text, copy_len);
        active_slot.len += copy_len;
        active_dirty = 1;
        flush_active_line();
        if (copy_len < scratch_slot.len) {
            uint8_t rem_len = scratch_slot.len - copy_len;
            memmove(scratch_slot.text, &scratch_slot.text[copy_len], rem_len);
            scratch_slot.len = rem_len;
            doc_write_line(cur_line + 1, &scratch_slot);
        } else {
            doc_delete_line(cur_line + 1);
        }
        set_doc_modified(1);
        render_viewport();
    }
}

static uint8_t confirm_discard_changes(void) {
    uint8_t k;
    if (!doc_modified) return 1;
    editor_set_status("Unsaved! Discard? Y/N");
    k = cgetc();
    if (k == 'y' || k == 'Y') {
        return 1;
    }
    editor_set_status("Canceled.");
    return 0;
}

static void handle_return(void) {
    uint8_t rem_len = active_slot.len - cur_col;
    uint8_t indent = 0;
    uint8_t prefix_len = 0;

    if (num_lines >= MAX_LINES) {
        editor_set_status("Max lines reached!");
        return;
    }

    while (indent < active_slot.len && indent < 16 && active_slot.text[indent] == ' ') {
        ++indent;
    }
    if (cur_col >= indent) {
        prefix_len = indent;
        if (active_slot.len >= indent + 2 && cur_col > indent + 2 &&
            (active_slot.text[indent] == '-' || active_slot.text[indent] == '*') &&
            active_slot.text[indent + 1] == ' ') {
            prefix_len = indent + 2;
        }
    }
    if ((uint16_t)prefix_len + rem_len > MAX_LINE_LEN) {
        prefix_len = 0;
    }

    memset(&scratch_slot, 0, sizeof(scratch_slot));
    if (prefix_len > 0) {
        memcpy(scratch_slot.text, active_slot.text, prefix_len);
    }
    if (rem_len > 0) {
        memcpy(&scratch_slot.text[prefix_len], &active_slot.text[cur_col], rem_len);
        active_slot.len = cur_col;
    }
    scratch_slot.len = prefix_len + rem_len;
    active_dirty = 1;
    flush_active_line();

    if (doc_insert_line(cur_line + 1, &scratch_slot)) {
        ++cur_line;
        cur_col = prefix_len;
        load_active_line();
        set_doc_modified(1);
        render_viewport();
    }
}

static void action_find(uint8_t prompt_user) {
    uint16_t start_line = cur_line;
    uint8_t start_col = (cur_col < active_slot.len) ? (cur_col + 1) : active_slot.len;
    uint8_t slen;
    uint16_t line_idx;

    if (prompt_user || last_search[0] == '\0') {
        if (!prompt_input("Find: ", last_search, 31)) {
            editor_set_status("Search canceled.");
            return;
        }
    }
    slen = (uint8_t)strlen(last_search);
    if (slen == 0) return;

    flush_active_line();
    for (line_idx = start_line; line_idx < num_lines; ++line_idx) {
        uint8_t col_start = (line_idx == start_line) ? start_col : 0;
        uint8_t c;
        if (line_idx == cur_line) {
            memcpy(&scratch_slot, &active_slot, sizeof(LineSlot));
        } else {
            doc_read_line(line_idx, &scratch_slot);
        }
        if (scratch_slot.len >= slen && col_start <= scratch_slot.len - slen) {
            for (c = col_start; c <= scratch_slot.len - slen; ++c) {
                if (memcmp(&scratch_slot.text[c], last_search, slen) == 0) {
                    cur_line = line_idx;
                    cur_col = c;
                    load_active_line();
                    render_viewport();
                    editor_set_status("Found (Ctrl+G:next)");
                    return;
                }
            }
        }
    }
    editor_set_status("Not found.");
}

static void action_copy_line(void) {
    if (!reu_present) {
        editor_set_status("Need REU.");
        return;
    }
    reu_stash(&active_slot, 0, REU_CLIP_OFFSET, sizeof(LineSlot));
    has_clipboard = 1;
    editor_set_status("Line copied.");
}

static void action_cut_line(void) {
    if (!reu_present) {
        editor_set_status("Need REU.");
        return;
    }
    reu_stash(&active_slot, 0, REU_CLIP_OFFSET, sizeof(LineSlot));
    has_clipboard = 1;
    if (num_lines > 1) {
        doc_delete_line(cur_line);
        if (cur_line >= num_lines) {
            cur_line = num_lines - 1;
        }
        load_active_line();
        if (cur_col > active_slot.len) {
            cur_col = active_slot.len;
        }
    } else {
        memset(&active_slot, 0, sizeof(LineSlot));
        active_dirty = 1;
        cur_col = 0;
    }
    set_doc_modified(1);
    render_viewport();
    editor_set_status("Line cut.");
}

static void action_paste_line(void) {
    if (!reu_present || !has_clipboard) {
        editor_set_status("Empty.");
        return;
    }
    if (num_lines >= MAX_LINES) {
        editor_set_status("Max lines reached!");
        return;
    }
    flush_active_line();
    reu_fetch(&scratch_slot, 0, REU_CLIP_OFFSET, sizeof(LineSlot));
    if (doc_insert_line(cur_line + 1, &scratch_slot)) {
        ++cur_line;
        cur_col = 0;
        load_active_line();
        set_doc_modified(1);
        render_viewport();
        editor_set_status("Line pasted.");
    }
}

static void action_server_browser(void) {
    static char files[14][48];
    uint8_t count, sel = 0, page_top = 0, i, k;
    const uint8_t page_size = 7;
    uint8_t list_w = (display_mode == DISP_40) ? 33 : 46;

    if (!confirm_discard_changes()) return;

    flush_active_line();
    editor_set_status("Connecting to Windows MD Server...");
    if (!net_ping()) {
        editor_set_status("Server offline (run build.ps1 -StartServer)");
        draw_top_bar_full();
        return;
    }

    count = net_list_files(files, 14);
    if (count == 0xFF) {
        editor_set_status("Error listing server directory!");
        return;
    }
    if (count == 0) {
        editor_set_status("Server folder has no .md files.");
        return;
    }

    for (i = VIEW_TOP_ROW; i <= VIEW_BOT_ROW; ++i) {
        fill_row(i, 32, COLOR_GREEN);
    }
    draw_str_at(2, 2, "=== WINDOWS MD SERVER ===", 0, COLOR_LIGHTGREEN, 25);
    draw_str_at(3, 2, "Up/Dn PgUp/Dn RET:Open", 0, COLOR_GREEN, 22);

    while (1) {
        uint8_t end_idx;
        while (sel < page_top) {
            page_top -= page_size;
        }
        while (sel >= page_top + page_size) {
            page_top += page_size;
        }
        end_idx = page_top + page_size;
        if (end_idx > count) end_idx = count;

        for (i = 0; i < page_size; ++i) {
            uint8_t idx = page_top + i;
            uint8_t row = 5 + i;
            if (idx < end_idx) {
                uint8_t is_sel = (idx == sel) ? 1 : 0;
                uint8_t col = is_sel ? COLOR_LIGHTGREEN : COLOR_GREEN;
                fill_row(row, is_sel ? (32 | 0x80) : 32, col);
                draw_str_at(row, 3, is_sel ? " > " : "   ", is_sel, col, 3);
                draw_ascii_at(row, 6, files[idx], is_sel, col, list_w);
            } else {
                fill_row(row, 32, COLOR_GREEN);
            }
        }

        k = cgetc();
        if (k == 0x11 && sel + 1 < count) { // CRSR DOWN
            ++sel;
        } else if (k == 0x91 && sel > 0) {  // CRSR UP
            --sel;
        } else if (k == 0x8B && page_top + page_size < count) { // Page Down
            sel = (sel + page_size < count) ? (sel + page_size) : (count - 1);
        } else if (k == 0x8A && page_top >= page_size) { // Page Up
            sel = (sel >= page_size) ? (sel - page_size) : 0;
        } else if (k == 0x0D) {             // RETURN -> Load selected file!
            strncpy(current_filename, files[sel], 47);
            current_filename[47] = '\0';
            editor_set_status("Downloading from Server...");
            if (net_download_doc(current_filename) == 1) {
                cur_line = 0;
                cur_col = 0;
                view_top_line = 0;
                view_left_col = 0;
                set_doc_modified(0);
                load_active_line();
                editor_set_status("Loaded from Windows MD Server!");
            } else {
                editor_set_status("Download failed!");
            }
            top_bar_dirty = 1;
            render_viewport();
            return;
        } else if (k == 0x5F || k == 0x03 || k == 0x1B) { // Left-arrow, STOP, or ESC -> Cancel
            editor_set_status("Canceled server browser.");
            top_bar_dirty = 1;
            render_viewport();
            return;
        }
    }
}

static void action_load_file(void) {
    char name_buf[48];
    uint8_t res;
    if (!confirm_discard_changes()) return;
    flush_active_line();
    strncpy(name_buf, current_filename, sizeof(name_buf));
    name_buf[47] = '\0';
    if (!prompt_input("Load File: ", name_buf, 47)) {
        editor_set_status("Load canceled.");
        return;
    }

    editor_set_status("Checking Windows Server...");
    if (net_ping()) {
        res = net_download_doc(name_buf);
        if (res == 1) {
            strncpy(current_filename, name_buf, 47);
            current_filename[47] = '\0';
            cur_line = 0;
            cur_col = 0;
            view_top_line = 0;
            view_left_col = 0;
            set_doc_modified(0);
            load_active_line();
            editor_set_status("Loaded from Windows Server!");
            top_bar_dirty = 1;
            render_viewport();
            return;
        } else if (res == 2) {
            editor_set_status("Not on Server; trying Drive 8...");
        } else {
            editor_set_status("Server transfer error!");
            draw_top_bar_full();
            return;
        }
    } else {
        editor_set_status("Server offline; trying Drive 8...");
    }

    if (disk_load_doc(name_buf)) {
        strncpy(current_filename, name_buf, 47);
        current_filename[47] = '\0';
        cur_line = 0;
        cur_col = 0;
        view_top_line = 0;
        view_left_col = 0;
        set_doc_modified(0);
        load_active_line();
        editor_set_status("Loaded from C64 Drive 8.");
        top_bar_dirty = 1;
        render_viewport();
    } else {
        editor_set_status("File not found (press F5 for list)");
        draw_top_bar_full();
    }
}

static void action_save_file(void) {
    char name_buf[48];
    flush_active_line();
    strncpy(name_buf, current_filename, sizeof(name_buf));
    name_buf[47] = '\0';
    if (!prompt_input("Save File: ", name_buf, 47)) {
        editor_set_status("Save canceled.");
        return;
    }
    strncpy(current_filename, name_buf, 47);
    current_filename[47] = '\0';

    editor_set_status("Uploading to Windows Server...");
    if (net_ping() && net_upload_doc(current_filename)) {
        set_doc_modified(0);
        editor_set_status("Saved to Windows 11 Server!");
        draw_top_bar_full();
        return;
    }

    editor_set_status("Saving to C64 Drive 8...");
    if (disk_save_doc(current_filename)) {
        set_doc_modified(0);
        editor_set_status("Saved to C64 Drive 8.");
    } else {
        editor_set_status("Save failed (Server & Drive 8)!");
    }
    draw_top_bar_full();
}

#define KEY_PAGE_UP   0x15
#define KEY_PAGE_DOWN 0x16
#define KEY_DOC_TOP   0xF0
#define KEY_DOC_BOT   0xF1

// Reads a key with support for Ctrl+Up/Down (Doc Top/Bottom), Tab+Up/Down & PgUp/PgDn (Page Up/Down),
// and Ctrl+Left/Right (Line Start/End) via C64 matrix register $00CB and modifier flag $028D.
static uint8_t editor_get_key(void) {
    while (1) {
        uint8_t cb = *(volatile uint8_t *)0x00CB;
        uint8_t sh = *(volatile uint8_t *)0x028D;

        // Matrix key 7 = CRSR Up/Down, Matrix key 2 = CRSR Left/Right
        // sh bit 2 (0x04) = CTRL, sh bit 1 (0x02) = C= (Tab), sh bit 0 (0x01) = SHIFT
        if ((cb == 7 || cb == 2) && (sh & 0x06) != 0) {
            uint8_t t0 = *(volatile uint8_t *)0x00A2;
            while (*(volatile uint8_t *)0x00CB == cb &&
                   (uint8_t)(*(volatile uint8_t *)0x00A2 - t0) < 8) {
            }
            *(volatile uint8_t *)0x00C6 = 0; // Flush any queued KERNAL cursor char
            if (cb == 2) {
                return (sh & 0x01) ? 0x13 : 0x93; // Ctrl+Left = Start of Line, Ctrl+Right = End of Line
            }
            if (sh & 0x04) {
                return (sh & 0x01) ? KEY_DOC_TOP : KEY_DOC_BOT; // Ctrl+Up = Top, Ctrl+Down = Bottom
            } else {
                return (sh & 0x01) ? KEY_PAGE_UP : KEY_PAGE_DOWN; // Tab+Up = PgUp, Tab+Down = PgDn
            }
        }

        if (kbhit()) {
            uint8_t k = cgetc();
            sh = *(volatile uint8_t *)0x028D;
            if (k == 0x91) {
                if (sh & 0x04) return KEY_DOC_TOP;
                if (sh & 0x02) return KEY_PAGE_UP;
            } else if (k == 0x11) {
                if (sh & 0x04) return KEY_DOC_BOT;
                if (sh & 0x02) return KEY_PAGE_DOWN;
            }
            return k;
        }
    }
}

static void action_jump_top(void) {
    if (cur_line > 0 || cur_col > 0) {
        flush_active_line();
        cur_line = 0;
        cur_col = 0;
        view_top_line = 0;
        view_left_col = 0;
        load_active_line();
        render_viewport();
    }
}

static void action_jump_bottom(void) {
    if (num_lines > 0) {
        flush_active_line();
        cur_line = num_lines - 1;
        load_active_line();
        cur_col = active_slot.len;
        render_viewport();
    }
}

static void action_page_up(void) {
    flush_active_line();
    if (cur_line == 0) {
        if (cur_col > 0) {
            move_cursor_horiz_fast(cur_col, 0);
        }
        return;
    }
    if (!wrap_mode) {
        if (cur_line >= (VIEW_HEIGHT - 1)) {
            cur_line -= (VIEW_HEIGHT - 1);
        } else {
            cur_line = 0;
        }
        if (view_top_line >= (VIEW_HEIGHT - 1)) {
            view_top_line -= (VIEW_HEIGHT - 1);
        } else {
            view_top_line = 0;
        }
        load_active_line();
        render_viewport();
    } else {
        uint8_t rows_moved = 0;
        while (cur_line > 0 && rows_moved < (VIEW_HEIGHT - 1)) {
            --cur_line;
            rows_moved += count_inactive_wrap_rows(cur_line);
        }
        view_top_line = cur_line;
        cur_col = 0;
        load_active_line();
        render_viewport();
    }
}

static void action_page_down(void) {
    flush_active_line();
    if (cur_line + 1 >= num_lines) {
        if (cur_col != active_slot.len) {
            move_cursor_horiz_fast(cur_col, active_slot.len);
        }
        return;
    }
    if (!wrap_mode) {
        cur_line += (VIEW_HEIGHT - 1);
        if (cur_line >= num_lines) {
            cur_line = num_lines - 1;
        }
        view_top_line += (VIEW_HEIGHT - 1);
        if (view_top_line > cur_line) {
            view_top_line = cur_line;
        }
        load_active_line();
        render_viewport();
    } else {
        uint8_t rows_moved = 0;
        while (cur_line + 1 < num_lines && rows_moved < (VIEW_HEIGHT - 1)) {
            rows_moved += count_inactive_wrap_rows(cur_line);
            ++cur_line;
        }
        cur_col = 0;
        load_active_line();
        render_viewport();
    }
}

static void action_new_doc(void) {
    if (!confirm_discard_changes()) return;
    flush_active_line();
    doc_clear();
    petscii_to_ascii_str(current_filename, "untitled.md", 31);
    cur_line = 0;
    cur_col = 0;
    view_top_line = 0;
    view_left_col = 0;
    doc_modified = 0;
    load_active_line();
    editor_set_status("New document in 16MB REU.");
    render_viewport();
}

static void action_help_screen(void) {
    uint8_t i;
    for (i = VIEW_TOP_ROW; i <= VIEW_BOT_ROW; ++i) {
        fill_row(i, 32, COLOR_GREEN);
    }

    draw_str_at(1,  3, "=== C64-MD KEYBOARD SHORTCUTS ===", 0, COLOR_LIGHTGREEN, 34);

    draw_str_at(3,  1, "[Function Keys & Display]", 0, COLOR_LIGHTGREEN, 25);
    draw_str_at(4,  2, "F1: Load File     F2: Shortcuts Help", 0, COLOR_GREEN, 36);
    draw_str_at(5,  2, "F3: Save File     F5: Browse Server", 0, COLOR_GREEN, 36);
    draw_str_at(6,  2, "F7: Wrap Mode     F8: New Document", 0, COLOR_GREEN, 36);
    draw_str_at(7,  2, "Tab+8: Cycle 40 / 64 / 80-Col Mode", 0, COLOR_GREEN, 36);

    draw_str_at(9,  1, "[Navigation & Editing]", 0, COLOR_LIGHTGREEN, 22);
    draw_str_at(10, 2, "Ctrl+Up / Ctrl+Dn : Top / Bottom Doc", 0, COLOR_GREEN, 36);
    draw_str_at(11, 2, "PgUp / PgDn       : Page Up / Down", 0, COLOR_GREEN, 36);
    draw_str_at(12, 2, "Tab+Up / Tab+Dn   : Page Up / Down", 0, COLOR_GREEN, 36);
    draw_str_at(13, 2, "HOME / END        : Line Start / End", 0, COLOR_GREEN, 36);
    draw_str_at(14, 2, "Ctrl+Left / Right : Line Start / End", 0, COLOR_GREEN, 36);
    draw_str_at(15, 2, "Ctrl+F/G : Find/Next", 0, COLOR_GREEN, 20);
    draw_str_at(16, 2, "Ctrl+K/Y/B: Cut/Cp/Pst", 0, COLOR_GREEN, 22);
    draw_str_at(17, 2, "Del/ESC  : Del/Cancel", 0, COLOR_GREEN, 21);

    draw_str_at(19, 1, "[Markdown Symbols (Direct or Tab+1..7)]", 0, COLOR_LIGHTGREEN, 39);
    draw_str_at(20, 2, "Tab+1 / ` : ` Backtick  Tab+2 / ~ : ~", 0, COLOR_GREEN, 37);
    draw_str_at(21, 2, "Tab+3 / _ : _ Underscr  Tab+4/5   : {}", 0, COLOR_GREEN, 38);
    draw_str_at(22, 2, "Tab+6 / | : | Pipe      Tab+7 / \\ : \\", 0, COLOR_GREEN, 37);

    editor_set_status("Press ANY KEY to return to editor...");
    (void)cgetc();
    editor_set_status("F1:Load F2:Help F3:Save F5:Srv F7:Wrap");
    top_bar_dirty = 1;
    render_viewport();
}

static void populate_default_welcome(void) {
    static const char * const init_lines[] = {
        "# Welcome to C64-MD (16MB REU Edition)",
        "",
        "Edit **Markdown** in green upper/lowercase!",
        "",
        "## Custom Markdown Keys (C= + 1..8):",
        "- C=+1: `backtick`   C=+2: ~tilde~",
        "- C=+3: _underscore_ C=+4/5: {braces}",
        "- C=+6: |pipe|       C=+7: \\backslash\\",
        "- C=+8: Cycle 40 / 64 / 80-Col Mode",
        "",
        "## Function Keys:",
        "- F1: Load File   F2: Shortcuts Help",
        "- F3: Save File   F5: Browse Server",
        "- F7: Wrap Mode   F8: New Document"
    };
    uint8_t i, k;
    doc_clear();
    for (i = 0; i < sizeof(init_lines) / sizeof(init_lines[0]); ++i) {
        memset(&scratch_slot, 0, sizeof(scratch_slot));
        scratch_slot.len = (uint8_t)strlen(init_lines[i]);
        for (k = 0; k < scratch_slot.len; ++k) {
            scratch_slot.text[k] = (char)petscii_to_ascii_char((uint8_t)init_lines[i][k]);
        }
        if (i == 0) {
            doc_write_line(0, &scratch_slot);
        } else {
            doc_insert_line(i, &scratch_slot);
        }
    }
}

void editor_init(void) {
    VIC.bordercolor = COLOR_BLACK;
    VIC.bgcolor0    = COLOR_BLACK;
    clrscr();
    textcolor(COLOR_GREEN);

    // Enable key repeat for all keys on C64 ($028A = 0x80) with snappy repeat speed
    *(uint8_t *)0x028A = 0x80;

    font_init();
    font_set_video_mode(display_mode != DISP_40);
    reu_init();
    net_init();
    petscii_to_ascii_str(current_filename, "welcome.md", 31);

    // Check if Windows Markdown Server is live and auto-load welcome.md if present!
    if (net_ping()) {
        if (net_download_doc(current_filename) != 1) {
            populate_default_welcome();
        } else {
            editor_set_status("Connected! Loaded welcome.md via TCP.");
        }
    } else {
        populate_default_welcome();
        if (reu_present) {
            editor_set_status("16MB REU Ready! F1:Load F3:Save F5:Srv");
        } else {
            editor_set_status("WARN: Enable REU (-reu) in VICE!");
        }
    }

    cur_line = 0;
    cur_col  = 0;
    load_active_line();
    draw_bottom_bar();
    render_viewport();
}

void editor_run(void) {
    while (1) {
        uint8_t k = editor_get_key();
        uint8_t ascii;
        uint16_t old_line;
        uint8_t old_col = cur_col;

        switch (k) {
            case KEY_DOC_TOP: // Ctrl + Up Arrow -> Jump to top of document
                action_jump_top();
                break;

            case KEY_DOC_BOT: // Ctrl + Down Arrow -> Jump to bottom of document
                action_jump_bottom();
                break;

            case KEY_PAGE_UP: // Page Up / Tab+Up / Ctrl+U -> Page Up
            case 0x8A:        // Page_Up key in VICE (mapped to F4 = 0x8A)
            case 0x10:        // Ctrl+P -> Page Up
                action_page_up();
                break;

            case KEY_PAGE_DOWN: // Page Down / Tab+Down / Ctrl+V -> Page Down
            case 0x8B:          // Page_Down key in VICE (mapped to F6 = 0x8B)
            case 0x04:          // Ctrl+D -> Page Down
            case 0x0E:          // Ctrl+N -> Page Down
                action_page_down();
                break;

            case 0x9B: // Tab + 8 (C= + 8) -> Cycle 40-Col -> 64-Col -> 80-Col Display Mode
                ++display_mode;
                if (display_mode > DISP_80) {
                    display_mode = DISP_40;
                }
                if (display_mode == DISP_64) {
                    screen_cols = 64;
                    font_set_video_mode(1);
                    editor_set_status("Display: 64-Column Hi-Res Mode");
                } else if (display_mode == DISP_80) {
                    screen_cols = 80;
                    font_set_video_mode(1);
                    editor_set_status("Display: 80-Column Hi-Res Bitmap Mode");
                } else {
                    screen_cols = 40;
                    font_set_video_mode(0);
                    editor_set_status("Display: 40-Column Hardware Text Mode");
                }
                top_bar_dirty = 1;
                render_viewport();
                break;

            case 0x1D: // CRSR RIGHT
                if (cur_col < active_slot.len) {
                    move_cursor_horiz_fast(cur_col, cur_col + 1);
                } else if (cur_line + 1 < num_lines) {
                    old_line = cur_line;
                    flush_active_line();
                    ++cur_line;
                    load_active_line();
                    cur_col = 0;
                    move_cursor_vert_fast(old_line, old_col);
                }
                break;

            case 0x9D: // CRSR LEFT
                if (cur_col > 0) {
                    move_cursor_horiz_fast(cur_col, cur_col - 1);
                } else if (cur_line > 0) {
                    old_line = cur_line;
                    flush_active_line();
                    --cur_line;
                    load_active_line();
                    cur_col = active_slot.len;
                    move_cursor_vert_fast(old_line, old_col);
                }
                break;

            case 0x11: // CRSR DOWN
                if (wrap_mode) {
                    uint8_t rem;
                    uint8_t cur_r = find_wrap_pos(cur_col, active_wrap_starts, wrap_cur_nrows, &rem);
                    if (cur_r + 1 < wrap_cur_nrows && active_wrap_starts[cur_r + 1] < active_slot.len) {
                        uint8_t next_start = active_wrap_starts[cur_r + 1];
                        uint8_t next_end   = active_wrap_starts[cur_r + 2];
                        uint8_t next_len   = next_end - next_start;
                        uint8_t target_col;
                        if (rem < next_len) {
                            target_col = next_start + rem;
                        } else if (next_end == active_slot.len && next_len < screen_cols) {
                            target_col = active_slot.len;
                        } else {
                            target_col = next_end - 1;
                        }
                        move_cursor_horiz_fast(cur_col, target_col);
                        break;
                    } else if (cur_line + 1 < num_lines) {
                        old_line = cur_line;
                        flush_active_line();
                        ++cur_line;
                        load_active_line();
                        if (active_slot.len == 0) {
                            cur_col = 0;
                        } else {
                            uint8_t row0_end;
                            (void)layout_line_wraps(&active_slot, 0, active_wrap_starts);
                            row0_end = active_wrap_starts[1];
                            if (rem < row0_end) {
                                cur_col = rem;
                            } else if (row0_end == active_slot.len && row0_end < screen_cols) {
                                cur_col = active_slot.len;
                            } else {
                                cur_col = row0_end - 1;
                            }
                        }
                        move_cursor_vert_fast(old_line, old_col);
                    }
                } else if (cur_line + 1 < num_lines) {
                    old_line = cur_line;
                    flush_active_line();
                    ++cur_line;
                    load_active_line();
                    move_cursor_vert_fast(old_line, old_col);
                }
                break;

            case 0x91: // CRSR UP
                if (wrap_mode) {
                    uint8_t rem;
                    uint8_t cur_r = find_wrap_pos(cur_col, active_wrap_starts, wrap_cur_nrows, &rem);
                    if (cur_r > 0) {
                        uint8_t prev_start = active_wrap_starts[cur_r - 1];
                        uint8_t prev_end   = active_wrap_starts[cur_r];
                        uint8_t prev_len   = prev_end - prev_start;
                        uint8_t target_col = (rem < prev_len) ? (uint8_t)(prev_start + rem) : (uint8_t)(prev_end - 1);
                        move_cursor_horiz_fast(cur_col, target_col);
                        break;
                    } else if (cur_line > 0) {
                        old_line = cur_line;
                        flush_active_line();
                        --cur_line;
                        load_active_line();
                        if (active_slot.len > 0) {
                            uint8_t prev_nrows = layout_line_wraps(&active_slot, 0, active_wrap_starts);
                            uint8_t last_r     = prev_nrows - 1;
                            uint8_t last_start = active_wrap_starts[last_r];
                            uint8_t last_len   = active_slot.len - last_start;
                            cur_col = (rem < last_len) ? (uint8_t)(last_start + rem) : active_slot.len;
                        } else {
                            cur_col = 0;
                        }
                        move_cursor_vert_fast(old_line, old_col);
                    }
                } else if (cur_line > 0) {
                    old_line = cur_line;
                    flush_active_line();
                    --cur_line;
                    load_active_line();
                    move_cursor_vert_fast(old_line, old_col);
                }
                break;

            case 0x13: // HOME -> Beginning of line (press twice for top of file)
                if (cur_col > 0) {
                    move_cursor_horiz_fast(cur_col, 0);
                } else if (cur_line > 0) {
                    old_line = cur_line;
                    flush_active_line();
                    cur_line = 0;
                    cur_col = 0;
                    load_active_line();
                    move_cursor_vert_fast(old_line, old_col);
                }
                break;

            case 0x93: // SHIFT+CLR -> Jump to end of current line
                if (cur_col != active_slot.len) {
                    move_cursor_horiz_fast(cur_col, active_slot.len);
                }
                break;

            case 0x14: // INST/DEL (Backspace)
                handle_backspace();
                break;

            case 0x92: // PC Delete key (Ctrl+0 -> PETSCII 0x92, Forward Delete)
                handle_delete();
                break;

            case 0x94: // SHIFT+INST (Insert space at cursor)
                if (active_slot.len < MAX_LINE_LEN) {
                    insert_char(' ');
                    if (cur_col > 0) {
                        move_cursor_horiz_fast(cur_col, cur_col - 1);
                    }
                } else {
                    editor_set_status("Line full (254 chars max)");
                }
                break;

            case 0x0D: // RETURN
                handle_return();
                break;

            case 0x06: // Ctrl+F -> Find
                action_find(1);
                break;

            case 0x07: // Ctrl+G -> Find Next
                action_find(0);
                break;

            case 0x0B: // Ctrl+K -> Cut line to REU clipboard
                action_cut_line();
                break;

            case 0x19: // Ctrl+Y -> Copy line to REU clipboard
                action_copy_line();
                break;

            case 0x02: // Ctrl+B -> Paste line from REU clipboard
                action_paste_line();
                break;

            case 0x85: // F1 -> Load File
                action_load_file();
                break;

            case 0x89: // F2 (Shift+F1) -> Keyboard Shortcuts Help
                action_help_screen();
                break;

            case 0x86: // F3 -> Save File
                action_save_file();
                break;

            case 0x87: // F5 -> Server Directory Browser
                action_server_browser();
                break;

            case 0x88: // F7 -> Cycle Horizontal Scroll -> Soft Wrap -> Word Wrap
                ++wrap_mode;
                if (wrap_mode > WRAP_WORD) {
                    wrap_mode = WRAP_NONE;
                }
                if (wrap_mode == WRAP_SOFT) {
                    editor_set_status(display_mode == DISP_80 ? "Mode: 80-Col Soft Wrap" :
                                      (display_mode == DISP_64 ? "Mode: 64-Col Soft Wrap" : "Mode: 40-Col Soft Wrap"));
                } else if (wrap_mode == WRAP_WORD) {
                    editor_set_status(display_mode == DISP_80 ? "Mode: 80-Col Word Wrap" :
                                      (display_mode == DISP_64 ? "Mode: 64-Col Word Wrap" : "Mode: 40-Col Word Wrap"));
                } else {
                    editor_set_status("Mode: 254-Col Horizontal Scroll");
                }
                top_bar_dirty = 1;
                render_viewport();
                break;

            case 0x8C: // F8 (Shift+F7) -> New Document
                action_new_doc();
                break;

            default:
                ascii = petscii_key_to_ascii(k);
                if (ascii >= 0x20 && ascii <= 0x7E) {
                    insert_char((char)ascii);
                }
                break;
        }
    }
}
