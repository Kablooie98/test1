#ifndef DISK_H
#define DISK_H

#include <stdint.h>

// Load a Markdown file from local C64 Drive 8 into the REU document buffer
uint8_t disk_load_doc(const char *filename);

// Save the current REU document buffer to local C64 Drive 8 (overwriting existing file)
uint8_t disk_save_doc(const char *filename);

#endif
