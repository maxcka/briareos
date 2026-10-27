/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_ADDRESS_H
#define CLI_INTERNAL_ADDRESS_H

#include <stdbool.h>
#include <stdint.h>

#include "loader/loader.h"

/**
 * Parse one complete unsigned decimal, hexadecimal, or octal integer.
 *
 * @param text Non-NULL numeric token; negative/overflow/trailing junk fails.
 * @param out Caller-owned value, preserved on failure.
 * @return SUCCESS for a valid uint64_t, otherwise FAILURE.
 */
int cli_parse_unsigned(const char *text, uint64_t *out);

/**
 * Validate an exact selected symbol independently of numeric/expression syntax.
 *
 * @param ldr Borrowed current image with section metadata.
 * @param symbol Borrowed non-NULL lookup result from this image.
 * @param out Caller-owned ELF byte address, unchanged on failure.
 * @param err Optional error output.
 * @return SUCCESS for an ordinary definition, or FAILURE/ERR_BAD_INPUT.
 */
int cli_resolve_symbol(const loader_t *ldr, const loader_symbol_t *symbol,
                        Elf64_Addr *out, err_t *err);

/**
 * Resolve numeric, exact symbol, or symbol+offset/symbol-offset byte addresses.
 *
 * @param ldr Loaded or empty image; symbolic results borrow no persistent state.
 * @param text Non-NULL token; leading digit/sign requires numeric parsing. Exact
 *             symbols win over expressions; offsets use unsigned C base prefixes.
 * @param out Caller-owned byte address, preserved on failure.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE for invalid numeric or unusable/missing symbols.
 */
int cli_resolve_address(const loader_t *ldr, const char *text,
                         Elf64_Addr *out, err_t *err);

/**
 * Check whether listing/completion may advertise a selected mapped symbol name.
 *
 * @param ldr Loader supplying current records, section metadata, and mapped bytes.
 * @param symbol Borrowed record from this image, not retained by this function.
 * @return True for a resolvable nonnumeric token whose first byte is mapped.
 *         Whitespace names are currently omitted; instruction alignment/extent
 *         and decoder coverage are not implied. Ineligible metadata is silent.
 */
bool cli_symbol_available(loader_t *ldr, const loader_symbol_t *symbol);

#endif
