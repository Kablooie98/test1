#include "net_acia.h"
#include "reu.h"
#include "editor.h"
#include <string.h>

// SwiftLink 6551 ACIA Registers at $DE00
#define ACIA_DATA   (*(volatile uint8_t *)0xDE00)
#define ACIA_STATUS (*(volatile uint8_t *)0xDE01)
#define ACIA_CMD    (*(volatile uint8_t *)0xDE02)
#define ACIA_CTRL   (*(volatile uint8_t *)0xDE03)

// Protocol constants
#define CMD_PING 0x01
#define CMD_LIST 0x02
#define CMD_GET  0x03
#define CMD_PUT  0x04

#define ACK_BYTE 0x06
#define NAK_BYTE 0x15
#define EOF_BYTE 0x00

uint8_t net_connected = 0;
static uint8_t acia_initialized = 0;

void net_init(void) {
    if (acia_initialized) return;
    // Programmatic reset of 6551 ACIA
    ACIA_STATUS = 0x00;
    // Command register: DTR=1 (bit 0), IRQ disabled (bit 1=1), RTS low/tx enabled (bits 2-3 = 10) -> 0x0B
    ACIA_CMD    = 0x0B;
    // Control register: 1 stop bit, 8 data bits, internal baud generator, 38400 bps (SwiftLink 0x1F)
    ACIA_CTRL   = 0x1F;
    acia_initialized = 1;
}

static void acia_flush_rx(void) {
    uint16_t guard = 512;
    while ((ACIA_STATUS & 0x08) && guard > 0) {
        (void)ACIA_DATA;
        --guard;
    }
}

static uint8_t acia_putc(uint8_t b) {
    // At 38,400 baud, 1 byte (10 bits) takes ~260 CPU cycles (~260 us) to shift out of the 6551 TX register!
    // Wait until TDRE (bit 4) is set, AND wait ~500 cycles using a volatile counter so cc65 never optimizes it away.
    volatile uint8_t delay;
    uint16_t timeout = 20000U;
    while ((ACIA_STATUS & 0x10) == 0 && --timeout > 0) { }
    ACIA_DATA = b;
    for (delay = 0; delay < 60; ++delay) { }
    return 1;
}

// Receive a byte and immediately send ACK_BYTE (0x06) for lockstep byte-level flow control!
// This guarantees the Windows server never transmits the next byte until the C64 has read ACIA_DATA.
static uint8_t acia_getc_ack(uint8_t *out_b, uint32_t timeout) {
    while ((ACIA_STATUS & 0x08) == 0) {
        if (--timeout == 0) return 0;
    }
    *out_b = ACIA_DATA;
    ACIA_DATA = ACK_BYTE;
    return 1;
}

static uint8_t acia_getc(uint8_t *out_b, uint32_t timeout) {
    while ((ACIA_STATUS & 0x08) == 0) {
        if (--timeout == 0) return 0;
    }
    *out_b = ACIA_DATA;
    return 1;
}

static uint8_t send_header(uint8_t cmd, const char *filename) {
    uint8_t nlen = filename ? (uint8_t)strlen(filename) : 0;
    uint8_t i;
    acia_flush_rx();
    if (!acia_putc(0x4D)) return 0; // ASCII 'M'
    if (!acia_putc(0x44)) return 0; // ASCII 'D'
    if (!acia_putc(cmd)) return 0;
    if (!acia_putc(nlen)) return 0;
    for (i = 0; i < nlen; ++i) {
        if (!acia_putc((uint8_t)filename[i])) return 0;
    }
    return 1;
}

uint8_t net_ping(void) {
    uint8_t r0;
    net_init();
    if (!send_header(CMD_PING, NULL)) {
        net_connected = 0;
        return 0;
    }
    if (!acia_getc(&r0, 50000UL) || r0 != ACK_BYTE) {
        net_connected = 0;
        return 0;
    }
    net_connected = 1;
    return 1;
}

uint8_t net_list_files(char out_names[][48], uint8_t max_files) {
    uint8_t status, count, i, len, j, b;
    if (!send_header(CMD_LIST, NULL)) return 0xFF;
    if (!acia_getc_ack(&status, 80000UL) || status != ACK_BYTE) return 0xFF;
    if (!acia_getc_ack(&count, 60000UL)) return 0xFF;

    for (i = 0; i < count; ++i) {
        if (!acia_getc_ack(&len, 80000UL)) return 0xFF;
        for (j = 0; j < len; ++j) {
            if (!acia_getc_ack(&b, 60000UL)) return 0xFF;
            if (i < max_files && j < 47) {
                out_names[i][j] = (char)b;
            }
        }
        if (i < max_files) {
            out_names[i][(len < 47) ? len : 47] = '\0';
        }
    }
    net_connected = 1;
    return (count < max_files) ? count : max_files;
}

static LineSlot io_slot;

uint8_t net_download_doc(const char *filename) {
    uint8_t status;
    uint16_t total_lines;
    uint8_t lo, hi;
    uint16_t idx;

    if (!send_header(CMD_GET, filename)) return 0;
    if (!acia_getc(&status, 80000UL)) return 0;
    if (status == NAK_BYTE) {
        // Server is online, but the requested file does not exist on the server
        net_connected = 1;
        return 2;
    }
    if (status != ACK_BYTE) return 0;
    // Acknowledge status byte to request line count
    ACIA_DATA = ACK_BYTE;

    // Read low byte with ACK, then read high byte WITHOUT ACK until doc_clear() finishes!
    if (!acia_getc_ack(&lo, 60000UL)) return 0;
    if (!acia_getc(&hi, 60000UL)) return 0;
    total_lines = (uint16_t)lo | ((uint16_t)hi << 8);

    // Initialize 2,048 REU free-list slots BEFORE acknowledging countHi so server waits!
    doc_clear();
    ACIA_DATA = ACK_BYTE;

    if (total_lines == 0) {
        return 1;
    }
    if (total_lines > MAX_LINES) {
        total_lines = MAX_LINES;
    }

    for (idx = 0; idx < total_lines; ++idx) {
        uint8_t retries = 5;
        while (1) {
            uint8_t llen, csum, calc_sum, k, b, ok;
            uint16_t t;

            // Disable 60Hz KERNAL IRQ during the line burst so keyboard scan never steals 350+ cycles!
            __asm__("sei");
            t = 60000U;
            ok = 1;
            while ((ACIA_STATUS & 0x08) == 0) {
                if (--t == 0) { ok = 0; break; }
            }
            if (ok) {
                llen = ACIA_DATA;
                calc_sum = llen;
                for (k = 0; k < llen; ++k) {
                    t = 15000U;
                    while ((ACIA_STATUS & 0x08) == 0) {
                        if (--t == 0) { ok = 0; break; }
                    }
                    if (!ok) break;
                    b = ACIA_DATA;
                    if (k < MAX_LINE_LEN) {
                        io_slot.text[k] = (char)b;
                    }
                    calc_sum ^= b;
                }
                if (ok) {
                    t = 15000U;
                    while ((ACIA_STATUS & 0x08) == 0) {
                        if (--t == 0) { ok = 0; break; }
                    }
                    if (ok) {
                        csum = ACIA_DATA;
                        if (csum != calc_sum) ok = 0;
                    }
                }
            }
            __asm__("cli");

            if (ok) {
                io_slot.len   = (llen > MAX_LINE_LEN) ? MAX_LINE_LEN : llen;
                io_slot.flags = 0;
                if (idx == 0) {
                    doc_write_line(0, &io_slot);
                } else {
                    doc_insert_line(idx, &io_slot);
                }
                if ((idx & 7) == 0 || idx + 1 == total_lines) {
                    editor_show_progress(idx + 1, total_lines);
                }
                // After stashing to REU, send 1 ACK per line and immediately enter RX loop on next cycle!
                ACIA_DATA = ACK_BYTE;
                break;
            } else {
                if (--retries == 0) return 0;
                acia_flush_rx();
                ACIA_DATA = NAK_BYTE;
            }
        }
    }
    net_connected = 1;
    return 1;
}

uint8_t net_upload_doc(const char *filename) {
    uint8_t status, ack;
    uint16_t idx;

    if (!send_header(CMD_PUT, filename)) return 0;
    if (!acia_getc(&status, 60000UL) || status != ACK_BYTE) return 0;

    // Send 16-bit line count
    if (!acia_putc((uint8_t)(num_lines & 0xFF))) return 0;
    if (!acia_putc((uint8_t)((num_lines >> 8) & 0xFF))) return 0;
    if (!acia_getc(&ack, 60000UL) || ack != ACK_BYTE) return 0;

    for (idx = 0; idx < num_lines; ++idx) {
        uint8_t k, csum;
        doc_read_line(idx, &io_slot);
        if (io_slot.len > MAX_LINE_LEN) io_slot.len = MAX_LINE_LEN;

        csum = io_slot.len;
        if (!acia_putc(io_slot.len)) return 0;
        for (k = 0; k < io_slot.len; ++k) {
            uint8_t b = (uint8_t)io_slot.text[k];
            csum ^= b;
            if (!acia_putc(b)) return 0;
        }
        if (!acia_putc(csum)) return 0;
        if (!acia_getc(&ack, 60000UL) || ack != ACK_BYTE) return 0;
        if ((idx & 7) == 0 || idx + 1 == num_lines) {
            editor_show_progress(idx + 1, num_lines);
        }
    }
    net_connected = 1;
    return 1;
}
