// Raw DEFLATE (RFC 1951) decoder for small buffers: the compressed title
// table of newer NACPs (TitlesDataFormat 1, "DEFLATE with wbits = -15").
#pragma once

#include <stddef.h>
#include <stdint.h>

// Returns 0 on success and sets *out_size. Negative on bad or truncated input
// or when the output does not fit.
int rawInflate(const uint8_t* source, size_t source_size,
               uint8_t* output, size_t output_capacity, size_t* out_size);
