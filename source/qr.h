// QR codes, for the phone page's address: byte mode, error correction level
// M (a smudge or a glare still reads), versions 1 to 10 (up to 213 bytes).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define QR_VERSION_MAX 10
#define QR_SIZE_MAX (17 + 4 * QR_VERSION_MAX)  // 57 modules a side.

// Makes the code for text. modules gets size x size bytes, row by row: 1 for a
// dark module, 0 for a light one (the 4-module light border around it isn't
// included). Returns the size (21 for version 1, 4 more each version), or 0
// if text is too long.
int qrEncode(const char *text, uint8_t modules[QR_SIZE_MAX * QR_SIZE_MAX]);
