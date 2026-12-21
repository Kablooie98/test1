#include "reu.h"
#include <string.h>

// REU Hardware Registers ($DF00-$DF0A)
#define REU_STATUS   (*(volatile uint8_t *)0xDF00)
#define REU_COMMAND  (*(volatile uint8_t *)0xDF01)
#define REU_C64BASE  (*(volatile uint16_t *)0xDF02)
#define REU_REUBASE  (*(volatile uint16_t *)0xDF04)
#define REU_REUBANK  (*(volatile uint8_t *)0xDF06)
#define REU_TLEN     (*(volatile uint16_t *)0xDF07)
#define REU_IRQMASK  (*(volatile uint8_t *)0xDF09)
#define REU_CONTROL  (*(volatile uint8_t *)0xDF0A)

// REU Command values (Bit 7 = Execute, Bit 4 = FF00 disabled -> Immediate Execute!)
#define REU_CMD_STASH 0x90  // C64 -> REU immediate
#define REU_CMD_FETCH 0x91  // REU -> C64 immediate

uint8_t reu_present = 0;
uint16_t num_lines = 1;
uint16_t line_slots[MAX_LINES];

// Bitmask of allocated 256-byte slots in REU (256 bytes instead of 4KB!)
static uint8_t slot_used[MAX_LINES / 8];
static uint8_t next_slot_byte = 0;

void reu_stash(const void *c64_addr, uint8_t reu_bank, uint16_t reu_offset, uint16_t length) {
    REU_CONTROL = 0x00; // Increment both C64 and REU addresses
    REU_C64BASE = (uint16_t)c64_addr;
    REU_REUBASE = reu_offset;
    REU_REUBANK = reu_bank;
    REU_TLEN    = length;
    REU_COMMAND = REU_CMD_STASH;
}

void reu_fetch(void *c64_addr, uint8_t reu_bank, uint16_t reu_offset, uint16_t length) {
    REU_CONTROL = 0x00;
    REU_C64BASE = (uint16_t)c64_addr;
    REU_REUBASE = reu_offset;
    REU_REUBANK = reu_bank;
    REU_TLEN    = length;
    REU_COMMAND = REU_CMD_FETCH;
}

static char sig_in[8];

uint8_t reu_init(void) {
    static const char sig_out[8] = "C64MDREU";

    memset(sig_in, 0, sizeof(sig_in));
    reu_stash(sig_out, 0, 0x0000, 8);
    reu_fetch(sig_in, 0, 0x0000, 8);

    if (memcmp(sig_out, sig_in, 8) == 0) {
        reu_present = 1;
    } else {
        reu_present = 0;
    }
    doc_clear();
    return reu_present;
}

// Convert slot_id (0..MAX_LINES-1) to REU Bank (1..16) and 16-bit offset
// 256 slots per 64KB REU bank:
// bank = 1 + (slot_id >> 8)
// offset = (slot_id & 0xFF) << 8
static void slot_to_reu(uint16_t slot_id, uint8_t *bank, uint16_t *offset) {
    *bank = (uint8_t)(1 + (slot_id >> 8));
    *offset = (uint16_t)((slot_id & 0xFF) << 8);
}

static uint16_t alloc_slot(void) {
    uint16_t cnt;
    uint8_t idx = next_slot_byte;
    for (cnt = 0; cnt < (MAX_LINES / 8); ++cnt) {
        uint8_t mask = slot_used[idx];
        if (mask != 0xFF) {
            uint8_t bit = 0;
            while (mask & (uint8_t)(1U << bit)) {
                ++bit;
            }
            slot_used[idx] = mask | (uint8_t)(1U << bit);
            next_slot_byte = idx;
            return ((uint16_t)idx << 3) | bit;
        }
        ++idx;
    }
    return 0xFFFF;
}

static void free_slot(uint16_t slot_id) {
    uint8_t idx = (uint8_t)(slot_id >> 3);
    if (slot_id < MAX_LINES) {
        slot_used[idx] &= (uint8_t)~(1U << (slot_id & 7));
        if (idx < next_slot_byte) {
            next_slot_byte = idx;
        }
    }
}

void doc_clear(void) {
    static const uint8_t zero = 0;
    uint8_t bank;
    uint16_t offset;
    memset(slot_used, 0, sizeof(slot_used));
    next_slot_byte = 0;

    num_lines = 1;
    line_slots[0] = alloc_slot();
    slot_to_reu(line_slots[0], &bank, &offset);
    REU_CONTROL = 0x80; // Fix C64 address to fill 256 zero bytes into REU
    REU_C64BASE = (uint16_t)&zero;
    REU_REUBASE = offset;
    REU_REUBANK = bank;
    REU_TLEN    = sizeof(LineSlot);
    REU_COMMAND = REU_CMD_STASH;
    REU_CONTROL = 0x00;
}

void doc_read_line(uint16_t line_idx, LineSlot *out_slot) {
    uint8_t bank;
    uint16_t offset;
    if (line_idx >= num_lines) {
        memset(out_slot, 0, sizeof(LineSlot));
        return;
    }
    slot_to_reu(line_slots[line_idx], &bank, &offset);
    reu_fetch(out_slot, bank, offset, sizeof(LineSlot));
}

// Fast 1-byte DMA read of just a line's length (byte 0 of the 256-byte REU slot)
uint8_t doc_read_line_len(uint16_t line_idx) {
    uint8_t bank;
    uint16_t offset;
    uint8_t len = 0;
    if (line_idx >= num_lines) return 0;
    slot_to_reu(line_slots[line_idx], &bank, &offset);
    reu_fetch(&len, bank, offset, 1);
    return len;
}

void doc_write_line(uint16_t line_idx, const LineSlot *in_slot) {
    uint8_t bank;
    uint16_t offset;
    if (line_idx >= num_lines) return;
    slot_to_reu(line_slots[line_idx], &bank, &offset);
    reu_stash(in_slot, bank, offset, sizeof(LineSlot));
}

uint8_t doc_insert_line(uint16_t at_idx, const LineSlot *in_slot) {
    uint16_t slot;
    uint16_t i;
    if (num_lines >= MAX_LINES || at_idx > num_lines) {
        return 0;
    }
    slot = alloc_slot();
    if (slot == 0xFFFF) return 0;

    for (i = num_lines; i > at_idx; --i) {
        line_slots[i] = line_slots[i - 1];
    }
    line_slots[at_idx] = slot;
    ++num_lines;
    doc_write_line(at_idx, in_slot);
    return 1;
}

void doc_delete_line(uint16_t at_idx) {
    uint16_t i;
    if (num_lines <= 1 || at_idx >= num_lines) return;
    free_slot(line_slots[at_idx]);
    for (i = at_idx; i < num_lines - 1; ++i) {
        line_slots[i] = line_slots[i + 1];
    }
    --num_lines;
}
