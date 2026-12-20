/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BASE_INTERNAL_BYTES_H
#define BASE_INTERNAL_BYTES_H

#include <stddef.h>
#include <stdint.h>

/**
 * Assemble an unsigned word from four little-endian bytes.
 * @param bytes Borrowed readable bytes with no host alignment requirement.
 * @return Numeric value of the four bytes.
 */
static inline uint32_t read_le32(const uint8_t bytes[4]) {
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

/**
 * Assemble a little-endian unsigned integer from a bounded byte sequence.
 * @param bytes Borrowed readable bytes, which may be unaligned.
 * @param size Integer width in bytes, from 1 through 8.
 * @return Numeric value of the supplied bytes, zero-extended to 64 bits.
 */
static inline uint64_t read_le_unsigned(const uint8_t *bytes, size_t size) {
    uint64_t value = 0;
    // Byte zero supplies bits 0..7; byte seven supplies bits 56..63.
    for (size_t i = 0; i < size; i++)
        value |= (uint64_t)bytes[i] << (i * 8);
    return value;
}

#endif
