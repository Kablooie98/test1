#ifndef EDITOR_H
#define EDITOR_H

#include <stdint.h>

// Initializes the screen, status bar, and loads a starter Markdown welcome note into REU
void editor_init(void);

// Runs the main interactive editor loop
void editor_run(void);

// Displays a status message on the bottom bar
void editor_set_status(const char *msg);

// Updates a fast [cur/total] line progress counter on the bottom bar during transfers
void editor_show_progress(uint16_t cur, uint16_t total);

#endif
