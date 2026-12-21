#ifndef NET_ACIA_H
#define NET_ACIA_H

#include <stdint.h>

extern uint8_t net_connected;

// Initialize SwiftLink 6551 ACIA at $DE00 (38,400 bps, 8N1)
void net_init(void);

// Ping the Windows 11 Markdown server; returns 1 if online, 0 on timeout
uint8_t net_ping(void);

// Fetch directory listing of .md files into out_names[][48] (up to max_files)
// Returns number of files received, or 0xFF on error.
uint8_t net_list_files(char out_names[][48], uint8_t max_files);

// Download a Markdown file from the Windows server directly into the REU document buffer!
// Returns: 1 = success, 2 = server online but file not found on server (NAK), 0 = connection error/timeout
uint8_t net_download_doc(const char *filename);

// Upload the current REU document buffer to the Windows server as a clean UTF-8 .md file!
// Returns 1 on success, 0 on error.
uint8_t net_upload_doc(const char *filename);

#endif
