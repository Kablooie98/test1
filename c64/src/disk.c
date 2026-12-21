#include "disk.h"
#include "reu.h"
#include <cbm.h>
#include <string.h>

static LineSlot disk_slot;
static char cbm_name[40];

uint8_t disk_load_doc(const char *filename) {
    uint16_t line_idx = 0;
    uint8_t got_any_bytes = 0;
    uint8_t b;

    // Build CBM filename: "name,s,r"
    cbm_name[0] = '\0';
    strncat(cbm_name, filename, 28);
    strcat(cbm_name, ",s,r");

    if (cbm_open(2, 8, CBM_READ, cbm_name) != 0) {
        return 0;
    }

    // Read the first byte BEFORE clearing the REU document!
    // In CBM DOS, cbm_open() always returns 0 even if the file does not exist on Drive 8;
    // the error status is only reported when attempting the first cbm_read().
    if (cbm_read(2, &b, 1) != 1 || cbm_k_readst() != 0) {
        // Check if it was a genuinely empty 0-byte file vs file-not-found
        cbm_close(2);
        return 0;
    }

    doc_clear();
    memset(&disk_slot, 0, sizeof(disk_slot));

    do {
        got_any_bytes = 1;
        if (b == 0x0D || b == 0x0A) {
            if (line_idx == 0) {
                doc_write_line(0, &disk_slot);
            } else if (line_idx < MAX_LINES) {
                doc_insert_line(line_idx, &disk_slot);
            }
            ++line_idx;
            memset(&disk_slot, 0, sizeof(disk_slot));
        } else if (disk_slot.len < MAX_LINE_LEN) {
            if (b >= 0xC1 && b <= 0xDA) b -= 0x80;
            disk_slot.text[disk_slot.len++] = (char)b;
        }
    } while (cbm_read(2, &b, 1) == 1);

    if (disk_slot.len > 0 || line_idx == 0) {
        if (line_idx == 0) {
            doc_write_line(0, &disk_slot);
        } else if (line_idx < MAX_LINES) {
            doc_insert_line(line_idx, &disk_slot);
        }
    }

    cbm_close(2);
    return got_any_bytes;
}

uint8_t disk_save_doc(const char *filename) {
    uint16_t idx;
    uint8_t nl = 0x0A;

    // Use "@0:filename,s,w" to overwrite existing file on Drive 8
    strcpy(cbm_name, "@0:");
    strncat(cbm_name, filename, 28);
    strcat(cbm_name, ",s,w");

    if (cbm_open(2, 8, CBM_WRITE, cbm_name) != 0) {
        return 0;
    }

    for (idx = 0; idx < num_lines; ++idx) {
        doc_read_line(idx, &disk_slot);
        if (disk_slot.len > 0) {
            cbm_write(2, disk_slot.text, disk_slot.len);
        }
        cbm_write(2, &nl, 1);
    }

    cbm_close(2);
    return 1;
}
