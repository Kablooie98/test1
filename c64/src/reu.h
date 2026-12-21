#ifndef REU_H
#define REU_H

#include <stdint.h>

#define MAX_LINES 2048
#define MAX_LINE_LEN 254

// Line Slot Format in REU (256 bytes per slot):
// Byte 0: Line length (0..254)
// Byte 1: Flags (reserved / wrap info)
// Bytes 2..255: Standard ASCII characters (not null-terminated, up to 254 chars)
typedef struct {
    uint8_t len;
    uint8_t flags;
    char text[MAX_LINE_LEN];
} LineSlot;

extern uint8_t reu_present;
extern uint16_t num_lines;
extern uint16_t line_slots[MAX_LINES];

// Detects and initializes the 16MB REU at $DF00
uint8_t reu_init(void);

// Raw DMA transfers between C64 RAM and 16MB REU
void reu_stash(const void *c64_addr, uint8_t reu_bank, uint16_t reu_offset, uint16_t length);
void reu_fetch(void *c64_addr, uint8_t reu_bank, uint16_t reu_offset, uint16_t length);

// Document Line Management in REU
void doc_clear(void);
void doc_read_line(uint16_t line_idx, LineSlot *out_slot);
uint8_t doc_read_line_len(uint16_t line_idx);
void doc_write_line(uint16_t line_idx, const LineSlot *in_slot);
uint8_t doc_insert_line(uint16_t at_idx, const LineSlot *in_slot);
void doc_delete_line(uint16_t at_idx);

#endif
