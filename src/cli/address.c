/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "cli/internal/address.h"

/**
 * Parse one complete unsigned address/size using C integer base prefixes.
 *
 * @param text Non-NULL token; negative, trailing junk, and overflow fail.
 * @param out Caller-owned numeric value, preserved on failure.
 * @return SUCCESS for a valid uint64_t, otherwise FAILURE.
 */
int cli_parse_unsigned(const char *text, uint64_t *out) {
    if (!*text || isspace((unsigned char)*text) || *text == '-')
        return FAILURE;
    char *end;
    errno = 0;
    unsigned long long value = strtoull(text, &end, 0);
    if (end == text || *end != '\0' || text[0] == '-' ||
        errno == ERANGE || value > UINT64_MAX)
        return FAILURE;
    *out = (uint64_t)value;
    return SUCCESS;
}

/**
 * Validate a selected symbol before interpreting st_value as an image address.
 *
 * @param ldr Current image with retained section metadata.
 * @param symbol Borrowed exact-name lookup result; must not be NULL.
 * @param out Caller-owned byte address, preserved on failure.
 * @param err Optional error output.
 * @return SUCCESS for an ordinary definition, otherwise FAILURE/ERR_BAD_INPUT.
 */
int cli_resolve_symbol(const loader_t *ldr, const loader_symbol_t *symbol,
                            Elf64_Addr *out, err_t *err) {
    const char *text = symbol->name;
    const Elf64_Sym *elf = &symbol->elf;
    if (elf->st_shndx == SHN_UNDEF) {
        err_set(err, ERR_BAD_INPUT, "symbol '%s' is undefined in this image", text);
        return FAILURE;
    }
    unsigned int type = ELF64_ST_TYPE(elf->st_info);
    // NOTYPE permits ordinary assembly labels such as branch_target. Unlike
    // automatic symbolication, the user has explicitly selected this label.
    if ((ldr->ehdr.e_type != ET_EXEC && ldr->ehdr.e_type != ET_DYN) ||
        elf->st_shndx >= SHN_LORESERVE || elf->st_shndx >= ldr->shdr_count ||
        (type != STT_FUNC && type != STT_OBJECT && type != STT_NOTYPE)) {
        err_set(err, ERR_BAD_INPUT, "symbol '%s' has no ordinary image address", text);
        return FAILURE;
    }
    Elf64_Xword flags = ldr->shdrs[elf->st_shndx].sh_flags;
    if (!(flags & SHF_ALLOC) || (flags & SHF_TLS)) {
        err_set(err, ERR_BAD_INPUT, "symbol '%s' has no ordinary image address", text);
        return FAILURE;
    }
    *out = elf->st_value;
    return SUCCESS;
}

/**
 * Resolve numeric input, an exact symbol, or one symbol-relative displacement.
 *
 * Numeric/sign prefixes retain numeric precedence. For other tokens, exact
 * lookup wins before splitting at the rightmost +/-. The base must itself be
 * an exact name: expressions are never evaluated recursively. Arithmetic uses
 * ELF virtual byte addresses; the eventual read/fetch validates mapped ranges.
 *
 * @param ldr Current image, borrowed and never modified.
 * @param text Numeric, symbol, or symbol+offset/symbol-offset token.
 * @param out Caller-owned address, unchanged on every failure.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE for malformed, unusable, or overflowing input.
 */
int cli_resolve_address(const loader_t *ldr, const char *text,
                         Elf64_Addr *out, err_t *err) {
    if (ldr == NULL || text == NULL || out == NULL || *text == '\0') {
        err_set(err, ERR_BAD_INPUT, "missing address or image");
        return FAILURE;
    }
    if (isdigit((unsigned char)*text) || *text == '+' || *text == '-') {
        if (cli_parse_unsigned(text, out) == SUCCESS)
            return SUCCESS;
        err_set(err, ERR_BAD_INPUT, "invalid address '%s'", text);
        return FAILURE;
    }
    const loader_symbol_t *symbol = loader_find_symbol(ldr, text);
    if (symbol != NULL)
        return cli_resolve_symbol(ldr, symbol, out, err);

    const char *separator = NULL;
    for (const char *p = text + 1; *p; p++) {
        if (*p == '+' || *p == '-')
            separator = p;
    }
    if (separator == NULL) {
        err_set(err, ERR_BAD_INPUT, "symbol '%s' not found", text);
        return FAILURE;
    }
    uint64_t displacement;
    if (!isdigit((unsigned char)separator[1]) ||
        cli_parse_unsigned(separator + 1, &displacement) != SUCCESS) {
        err_set(err, ERR_BAD_INPUT, "invalid symbol offset in '%s'", text);
        return FAILURE;
    }
    size_t length = (size_t)(separator - text);
    char *name = malloc(length + 1);
    if (name == NULL) {
        err_set(err, ERR_HEAP, "allocating symbol expression name");
        return FAILURE;
    }
    memcpy(name, text, length);
    name[length] = '\0';
    symbol = loader_find_symbol(ldr, name);
    if (symbol == NULL)
        err_set(err, ERR_BAD_INPUT, "symbol '%s' not found", name);
    free(name);
    if (symbol == NULL)
        return FAILURE;
    Elf64_Addr base;
    if (cli_resolve_symbol(ldr, symbol, &base, err) != SUCCESS)
        return FAILURE;
    if ((*separator == '+' && displacement > UINT64_MAX - base) ||
        (*separator == '-' && displacement > base)) {
        err_set(err, ERR_BAD_INPUT, "symbol address arithmetic overflows in '%s'", text);
        return FAILURE;
    }
    *out = *separator == '+' ? base + displacement : base - displacement;
    return SUCCESS;
}

/**
 * Share symbol-listing eligibility with completion without logging rejected data.
 *
 * @param ldr Loader providing the current image and mapped byte reads.
 * @param symbol Borrowed symbol record from the loader, never retained.
 * @return True for a selected ordinary mapped symbol with an enterable name.
 */
bool cli_symbol_available(loader_t *ldr, const loader_symbol_t *symbol) {
    const char *name = symbol->name;
    if (!*name || isdigit((unsigned char)*name) || *name == '+' || *name == '-')
        return false;
    for (const char *p = name; *p; p++) {
        if (isspace((unsigned char)*p))
            return false;
    }
    if (loader_find_symbol(ldr, name) != symbol)
        return false;

    Elf64_Addr address;
    uint8_t byte;
    err_t error;
    err_clear(&error);
    return cli_resolve_address(ldr, name, &address, &error) == SUCCESS &&
           loader_read(ldr, address, &byte, sizeof(byte), &error) == SUCCESS;
}
