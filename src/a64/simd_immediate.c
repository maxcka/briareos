/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/* Architectural MOVI/MVNI transformations, independent of instruction dispatch. */
#include <stddef.h>
#include <stdint.h>

#include "a64/internal/a64.h"

/**
 * Check a SIMD immediate's element size, modifier, and inversion combination.
 *
 * @param mode LSL, MSL, or byte-mask expansion.
 * @param width Element width in bits.
 * @param shift Modifier amount in bits.
 * @param invert Whether the result is complemented for MVNI.
 * @return True for a supported architectural transformation, false otherwise.
 */
bool a64_simd_immediate_shape_valid(a64_simd_immediate_mode_t mode,
                                   unsigned int width, unsigned int shift, bool invert) {
    switch (mode) {
        case A64_SIMD_IMMEDIATE_LSL:
            if (width == 8)
                return shift == 0 && !invert;
            return (width == 16 || width == 32) && shift < width && shift % 8 == 0;
        case A64_SIMD_IMMEDIATE_MSL:
            return width == 32 && (shift == 8 || shift == 16);
        case A64_SIMD_IMMEDIATE_BYTE_MASK:
            return width == 64 && shift == 0 && !invert;
        default:
            return false;
    }
}

/**
 * Expand imm8 using the reviewed non-FP AdvSIMDExpandImm cases and MVNI inversion.
 *
 * @param immediate Literal/modifier input; its pattern field is ignored.
 * @param pattern Caller-owned unsigned 64-bit output, preserved on failure.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with ERR_BAD_INPUT for invalid arguments/shape.
 */
int a64_expand_simd_immediate(const a64_simd_modified_immediate_t *immediate,
                              uint64_t *pattern, err_t *err) {
    if (immediate == NULL || pattern == NULL ||
        !a64_simd_immediate_shape_valid(immediate->mode, immediate->element_width,
                                        immediate->shift, immediate->invert)) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 SIMD modified immediate");
        return FAILURE;
    }

    uint64_t result = 0;
    if (immediate->mode == A64_SIMD_IMMEDIATE_BYTE_MASK) {
        /* imm8 bit i supplies all eight bits of output byte i, including bit 63. */
        for (unsigned int byte = 0; byte < 8; byte++) {
            if (immediate->literal & (1U << byte))
                result |= UINT64_C(0xff) << (8 * byte);
        }
    } else {
        uint64_t element = (uint64_t)immediate->literal << immediate->shift;
        if (immediate->mode == A64_SIMD_IMMEDIATE_MSL)
            element |= (UINT64_C(1) << immediate->shift) - 1;
        for (unsigned int bit = 0; bit < 64; bit += immediate->element_width)
            result |= element << bit;
        // Complement after replication so MVNI fills every bit of each element.
        if (immediate->invert)
            result = ~result;
    }
    *pattern = result;
    return SUCCESS;
}
