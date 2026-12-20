/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <string.h>

#include "a64/internal/a64.h"

/* Pack the architectural five-field identity in encoding order. Bit 15 is
 * the implicit high bit of op0 and bits 14:0 are the encoded selector.
 */
#define SYSTEM_REGISTER(op0, op1, crn, crm, op2) \
    (((op0) << 14) | ((op1) << 11) | ((crn) << 7) | ((crm) << 3) | (op2))

enum {
    SELECTOR_SPSEL = SYSTEM_REGISTER(3, 0, 4, 2, 0),
    SELECTOR_SCTLR_EL3 = SYSTEM_REGISTER(3, 6, 1, 0, 0),
    SELECTOR_SCR_EL3 = SYSTEM_REGISTER(3, 6, 1, 1, 0),
    SELECTOR_SPSR_EL3 = SYSTEM_REGISTER(3, 6, 4, 0, 0),
    SELECTOR_ELR_EL3 = SYSTEM_REGISTER(3, 6, 4, 0, 1),
    SELECTOR_VBAR_EL3 = SYSTEM_REGISTER(3, 6, 12, 0, 0),
};

typedef struct {
    const char *name;
    unsigned int bit;
    const char *meaning;
} system_register_bit_t;

typedef struct {
    const char *label;
    unsigned int byte_offset;
} exception_vector_offset_t;

/* Selected control fields for BL31. Optional features and higher-level
 * configuration can affect whether a control is implemented or effective.
 */
static const system_register_bit_t sctlr_el3_bits[] = {
    {"EE", 25, "EL3 endianness control (0 = little-endian)"},
    {"WXN", 19, "Treat writable mappings as execute-never when translation is enabled"},
    {"I", 12, "Instruction cacheability control"},
    {"SA", 3, "Stack pointer alignment check"},
    {"C", 2, "Data cacheability control"},
    {"A", 1, "Data alignment check"},
    {"M", 0, "EL3 stage 1 address translation enable"},
};

static const system_register_bit_t scr_el3_bits[] = {
    {"NSE", 62, "Lower-level Security state selector with NS when FEAT_RME is present"},
    {"EEL2", 18, "Secure EL2 enable when supported"},
    {"TWE", 13, "WFE trap control"},
    {"TWI", 12, "WFI trap control"},
    {"ST", 11, "Secure physical timer access control"},
    {"RW", 10, "Execution state control for the next lower EL (1 = AArch64 where configurable)"},
    {"SIF", 9, "Secure instruction fetch restriction from Non-secure memory"},
    {"HCE", 8, "HVC instruction enable where supported"},
    {"SMD", 7, "SMC instruction disable control"},
    {"EA", 3, "External abort and SError routing control"},
    {"FIQ", 2, "FIQ routing control"},
    {"IRQ", 1, "IRQ routing control"},
    {"NS", 0, "Lower-level Security state selector (1 = Non-secure without FEAT_RME)"},
};

static const system_register_bit_t spsr_el3_bits[] = {
    {"N", 31, "Saved negative flag"},
    {"Z", 30, "Saved zero flag"},
    {"C", 29, "Saved carry flag"},
    {"V", 28, "Saved overflow flag"},
    {"D", 9, "Saved debug exception mask"},
    {"A", 8, "Saved SError mask"},
    {"I", 7, "Saved IRQ mask"},
    {"F", 6, "Saved FIQ mask"},
};

/* Architectural spellings observed in the reference BL31 build, in encoded
 * order. Other tuples use generic spelling, including implementation-defined
 * register selectors. Names are presentation data and never gate decoding.
 */
static const struct {
    uint16_t selector;
    const char *name;
} system_register_names[] = {
    {SYSTEM_REGISTER(2, 0, 0, 2, 0), "mdccint_el1"},
    {SYSTEM_REGISTER(2, 0, 0, 2, 2), "mdscr_el1"},
    {SYSTEM_REGISTER(2, 0, 1, 3, 4), "osdlr_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 0, 0), "midr_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 0, 5), "mpidr_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 0, 6), "revidr_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 4, 0), "id_aa64pfr0_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 4, 1), "id_aa64pfr1_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 4, 5), "id_aa64smfr0_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 5, 0), "id_aa64dfr0_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 5, 1), "id_aa64dfr1_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 6, 1), "id_aa64isar1_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 6, 2), "id_aa64isar2_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 7, 0), "id_aa64mmfr0_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 7, 1), "id_aa64mmfr1_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 7, 2), "id_aa64mmfr2_el1"},
    {SYSTEM_REGISTER(3, 0, 0, 7, 3), "id_aa64mmfr3_el1"},
    {SYSTEM_REGISTER(3, 0, 1, 0, 0), "sctlr_el1"},
    {SYSTEM_REGISTER(3, 0, 1, 0, 1), "actlr_el1"},
    {SYSTEM_REGISTER(3, 0, 1, 0, 2), "cpacr_el1"},
    {SYSTEM_REGISTER(3, 0, 1, 0, 3), "sctlr2_el1"},
    {SYSTEM_REGISTER(3, 0, 1, 2, 1), "trfcr_el1"},
    {SYSTEM_REGISTER(3, 0, 2, 0, 0), "ttbr0_el1"},
    {SYSTEM_REGISTER(3, 0, 2, 0, 1), "ttbr1_el1"},
    {SYSTEM_REGISTER(3, 0, 2, 0, 2), "tcr_el1"},
    {SYSTEM_REGISTER(3, 0, 2, 0, 3), "tcr2_el1"},
    {SYSTEM_REGISTER(3, 0, 2, 5, 0), "gcscr_el1"},
    {SYSTEM_REGISTER(3, 0, 2, 5, 1), "gcspr_el1"},
    {SYSTEM_REGISTER(3, 0, 2, 5, 2), "gcscre0_el1"},
    {SYSTEM_REGISTER(3, 0, 4, 0, 0), "spsr_el1"},
    {SYSTEM_REGISTER(3, 0, 4, 0, 1), "elr_el1"},
    {SYSTEM_REGISTER(3, 0, 4, 1, 0), "sp_el0"},
    {SELECTOR_SPSEL, "spsel"},
    {SYSTEM_REGISTER(3, 0, 4, 2, 2), "currentel"},
    {SYSTEM_REGISTER(3, 0, 5, 1, 0), "afsr0_el1"},
    {SYSTEM_REGISTER(3, 0, 5, 1, 1), "afsr1_el1"},
    {SYSTEM_REGISTER(3, 0, 5, 2, 0), "esr_el1"},
    {SYSTEM_REGISTER(3, 0, 6, 0, 0), "far_el1"},
    {SYSTEM_REGISTER(3, 0, 7, 4, 0), "par_el1"},
    {SYSTEM_REGISTER(3, 0, 10, 2, 0), "mair_el1"},
    {SYSTEM_REGISTER(3, 0, 10, 2, 2), "pire0_el1"},
    {SYSTEM_REGISTER(3, 0, 10, 2, 3), "pir_el1"},
    {SYSTEM_REGISTER(3, 0, 10, 2, 4), "por_el1"},
    {SYSTEM_REGISTER(3, 0, 10, 2, 5), "s2por_el1"},
    {SYSTEM_REGISTER(3, 0, 10, 3, 0), "amair_el1"},
    {SYSTEM_REGISTER(3, 0, 12, 0, 0), "vbar_el1"},
    {SYSTEM_REGISTER(3, 0, 12, 1, 0), "isr_el1"},
    {SYSTEM_REGISTER(3, 0, 12, 1, 1), "disr_el1"},
    {SYSTEM_REGISTER(3, 0, 12, 8, 2), "icc_hppir0_el1"},
    {SYSTEM_REGISTER(3, 0, 12, 12, 2), "icc_hppir1_el1"},
    {SYSTEM_REGISTER(3, 0, 13, 0, 1), "contextidr_el1"},
    {SYSTEM_REGISTER(3, 0, 13, 0, 4), "tpidr_el1"},
    {SYSTEM_REGISTER(3, 0, 13, 0, 7), "scxtnum_el1"},
    {SYSTEM_REGISTER(3, 0, 14, 1, 0), "cntkctl_el1"},
    {SYSTEM_REGISTER(3, 1, 0, 0, 0), "ccsidr_el1"},
    {SYSTEM_REGISTER(3, 1, 0, 0, 1), "clidr_el1"},
    {SYSTEM_REGISTER(3, 2, 0, 0, 0), "csselr_el1"},
    {SYSTEM_REGISTER(3, 3, 0, 0, 1), "ctr_el0"},
    {SYSTEM_REGISTER(3, 3, 0, 0, 7), "dczid_el0"},
    {SYSTEM_REGISTER(3, 3, 2, 5, 1), "gcspr_el0"},
    {SYSTEM_REGISTER(3, 3, 4, 2, 1), "daif"},
    {SYSTEM_REGISTER(3, 3, 4, 2, 5), "dit"},
    {SYSTEM_REGISTER(3, 3, 4, 2, 6), "ssbs"},
    {SYSTEM_REGISTER(3, 3, 9, 12, 0), "pmcr_el0"},
    {SYSTEM_REGISTER(3, 3, 9, 13, 0), "pmccntr_el0"},
    {SYSTEM_REGISTER(3, 3, 13, 0, 2), "tpidr_el0"},
    {SYSTEM_REGISTER(3, 3, 13, 0, 3), "tpidrro_el0"},
    {SYSTEM_REGISTER(3, 3, 13, 0, 7), "scxtnum_el0"},
    {SYSTEM_REGISTER(3, 3, 14, 0, 0), "cntfrq_el0"},
    {SYSTEM_REGISTER(3, 4, 1, 0, 0), "sctlr_el2"},
    {SYSTEM_REGISTER(3, 4, 1, 1, 0), "hcr_el2"},
    {SYSTEM_REGISTER(3, 4, 1, 1, 4), "hfgrtr_el2"},
    {SYSTEM_REGISTER(3, 4, 1, 1, 5), "hfgwtr_el2"},
    {SYSTEM_REGISTER(3, 4, 1, 1, 6), "hfgitr_el2"},
    {SYSTEM_REGISTER(3, 4, 1, 2, 2), "hcrx_el2"},
    {SYSTEM_REGISTER(3, 4, 2, 5, 0), "gcscr_el2"},
    {SYSTEM_REGISTER(3, 4, 4, 0, 0), "spsr_el2"},
    {SYSTEM_REGISTER(3, 4, 4, 0, 1), "elr_el2"},
    {SYSTEM_REGISTER(3, 4, 4, 1, 0), "sp_el1"},
    {SYSTEM_REGISTER(3, 4, 5, 2, 0), "esr_el2"},
    {SYSTEM_REGISTER(3, 4, 12, 0, 0), "vbar_el2"},
    {SELECTOR_SCTLR_EL3, "sctlr_el3"},
    {SYSTEM_REGISTER(3, 6, 1, 0, 3), "sctlr2_el3"},
    {SELECTOR_SCR_EL3, "scr_el3"},
    {SYSTEM_REGISTER(3, 6, 1, 1, 2), "cptr_el3"},
    {SYSTEM_REGISTER(3, 6, 1, 2, 0), "zcr_el3"},
    {SYSTEM_REGISTER(3, 6, 1, 2, 6), "smcr_el3"},
    {SYSTEM_REGISTER(3, 6, 1, 3, 1), "mdcr_el3"},
    {SYSTEM_REGISTER(3, 6, 2, 0, 0), "ttbr0_el3"},
    {SYSTEM_REGISTER(3, 6, 2, 0, 2), "tcr_el3"},
    {SELECTOR_SPSR_EL3, "spsr_el3"},
    {SELECTOR_ELR_EL3, "elr_el3"},
    {SYSTEM_REGISTER(3, 6, 5, 2, 0), "esr_el3"},
    {SYSTEM_REGISTER(3, 6, 6, 0, 0), "far_el3"},
    {SYSTEM_REGISTER(3, 6, 10, 2, 0), "mair_el3"},
    {SYSTEM_REGISTER(3, 6, 10, 5, 0), "mpam3_el3"},
    {SELECTOR_VBAR_EL3, "vbar_el3"},
    {SYSTEM_REGISTER(3, 6, 12, 12, 4), "icc_ctlr_el3"},
    {SYSTEM_REGISTER(3, 6, 12, 12, 5), "icc_sre_el3"},
    {SYSTEM_REGISTER(3, 6, 13, 0, 2), "tpidr_el3"},
};

/**
 * Check field widths before packing an MRS or register MSR selector.
 * @param reg Borrowed selector, possibly NULL.
 * @return True for the architectural field ranges.
 */
static bool valid_selector(const a64_system_register_t *reg) {
    return reg != NULL && (reg->op0 == 2 || reg->op0 == 3) && reg->op1 <= 7 &&
           reg->crn <= 15 && reg->crm <= 15 && reg->op2 <= 7;
}

const char *a64_system_register_name(const a64_system_register_t *reg) {
    if (!valid_selector(reg))
        return NULL;
    uint16_t selector = SYSTEM_REGISTER(reg->op0, reg->op1, reg->crn, reg->crm, reg->op2);
    for (size_t i = 0; i < sizeof(system_register_names) / sizeof(system_register_names[0]); i++) {
        if (system_register_names[i].selector == selector)
            return system_register_names[i].name;
    }
    return NULL;
}

/**
 * Compare a prefix with a lowercase architectural name in ASCII.
 * @param text Borrowed user spelling, possibly empty.
 * @param name Borrowed lowercase table spelling.
 * @return True if the name begins with the prefix regardless of ASCII case.
 */
static bool matches_name_prefix(const char *text, const char *name) {
    for (; *text; text++, name++) {
        char letter = *text;
        if (letter >= 'A' && letter <= 'Z')
            letter += 'a' - 'A';
        if (letter != *name)
            return false;
    }
    return true;
}

const char *a64_next_system_register_name(const char *prefix, size_t *cursor) {
    if (prefix == NULL || cursor == NULL)
        return NULL;
    while (*cursor < sizeof(system_register_names) / sizeof(system_register_names[0])) {
        const char *name = system_register_names[(*cursor)++].name;
        if (matches_name_prefix(prefix, name))
            return name;
    }
    return NULL;
}

/**
 * Parse all five decimal fields of a generic selector spelling.
 * @param text Borrowed token such as s3_6_c12_c0_0.
 * @param out Caller-owned selector, preserved on failure.
 * @return True if the entire spelling fits the architectural field ranges.
 */
static bool parse_generic_selector(const char *text, a64_system_register_t *out) {
    /* Restrict scanf to digits and syntax characters. Field widths bound every
     * conversion, and the final position check rejects extra input. */
    if (text[strspn(text, "sScC_0123456789")] != '\0')
        return false;
    char prefix, crn_prefix, crm_prefix;
    unsigned int op0, op1, crn, crm, op2;
    int end;
    if (sscanf(text, "%c%1u_%1u_%c%2u_%c%2u_%1u%n", &prefix, &op0, &op1,
               &crn_prefix, &crn, &crm_prefix, &crm, &op2, &end) != 8 ||
        text[end] != '\0' || (prefix != 's' && prefix != 'S') ||
        (crn_prefix != 'c' && crn_prefix != 'C') ||
        (crm_prefix != 'c' && crm_prefix != 'C'))
        return false;
    a64_system_register_t candidate = {op0, op1, crn, crm, op2};
    if (!valid_selector(&candidate))
        return false;
    *out = candidate;
    return true;
}

bool a64_parse_system_register(const char *text, a64_system_register_t *out) {
    if (text == NULL || out == NULL)
        return false;
    size_t length = strlen(text);
    for (size_t i = 0; i < sizeof(system_register_names) / sizeof(system_register_names[0]); i++) {
        const char *name = system_register_names[i].name;
        if (matches_name_prefix(text, name) && name[length] == '\0') {
            uint16_t selector = system_register_names[i].selector;
            *out = (a64_system_register_t){
                .op0 = selector >> 14,
                .op1 = (selector >> 11) & 7,
                .crn = (selector >> 7) & 15,
                .crm = (selector >> 3) & 15,
                .op2 = selector & 7,
            };
            return true;
        }
    }
    return parse_generic_selector(text, out);
}

/**
 * Write the numeric spelling used by both assembly and inspection.
 * @param out Caller-owned output stream.
 * @param reg Borrowed valid selector.
 * @return fprintf result, negative on a write failure.
 */
static int fprint_selector(FILE *out, const a64_system_register_t *reg) {
    return fprintf(out, "s%u_%u_c%u_c%u_%u", (unsigned)reg->op0, (unsigned)reg->op1,
                   (unsigned)reg->crn, (unsigned)reg->crm, (unsigned)reg->op2);
}

int a64_fprint_system_register_name(FILE *out, const a64_system_register_t *reg, err_t *err) {
    if (out == NULL || !valid_selector(reg)) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 system-register selector or output stream");
        return FAILURE;
    }
    const char *name = a64_system_register_name(reg);
    int result = name != NULL ? fputs(name, out) : fprint_selector(out, reg);
    if (result < 0) {
        errno_set(err, ERR_IO, "failed to print A64 system register");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Print selected single-bit fields from a supplied raw value.
 * @param out Caller-owned stream; the caller checks stream errors.
 * @param bits Borrowed table of architectural bit numbers and meanings.
 * @param count Number of entries in bits.
 * @param value Raw 64-bit register value.
 */
static void fprint_bits(FILE *out, const system_register_bit_t *bits, size_t count,
                        uint64_t value) {
    for (size_t i = 0; i < count; i++) {
        unsigned int bit = (unsigned int)((value >> bits[i].bit) & 1);
        fprintf(out, "  %s [%u] = %u  %s\n", bits[i].name, bits[i].bit, bit, bits[i].meaning);
    }
}

/**
 * Interpret the stack pointer selection recorded in PSTATE.SP.
 *
 * The selected SP_ELx depends on the current exception level, which is
 * not part of the supplied SPSel value. Only bit zero controls selection.
 *
 * @param out Caller-owned stream; the caller checks stream errors.
 * @param value Raw 64-bit SPSel value.
 */
static void fprint_stack_pointer_select(FILE *out, uint64_t value) {
    if (value & UINT64_C(1))
        fputs("  SP [0] = 1  SP_ELx (current exception level's stack pointer)\n", out);
    else
        fputs("  SP [0] = 0  SP_EL0\n", out);

    if (value & ~UINT64_C(1))
        fputs("  RES0 [63:1] has nonzero bits\n", out);
}

/**
 * Interpret the saved mode and selected flags for an AArch64 exception return.
 * @param out Caller-owned stream; the caller checks stream errors.
 * @param value Raw SPSR_EL3 bits. AArch32 gets a raw mode indicator only.
 */
static void fprint_saved_status(FILE *out, uint64_t value) {
    static const char *const aarch64_modes[16] = {
        [0x0] = "AArch64 EL0 (SP_EL0)",
        [0x4] = "AArch64 EL1t (SP_EL0)", [0x5] = "AArch64 EL1h (SP_EL1)",
        [0x8] = "AArch64 EL2t (SP_EL0)", [0x9] = "AArch64 EL2h (SP_EL2)",
        [0xc] = "AArch64 EL3t (SP_EL0)", [0xd] = "AArch64 EL3h (SP_EL3)",
    };
    unsigned int mode = (unsigned int)(value & 0x1f);
    if (mode & 0x10) {
        fprintf(out, "  M [4:0] = 0x%x  AArch32 state (field layout unavailable)\n", mode);
        return;
    }
    const char *name = aarch64_modes[mode];
    fprintf(out, "  M [4:0] = 0x%x  %s\n", mode, name != NULL ? name : "Reserved AArch64 mode");
    fprint_bits(out, spsr_el3_bits, sizeof(spsr_el3_bits) / sizeof(spsr_el3_bits[0]), value);
}

/**
 * Print the EL3 vector base and the addresses of all 16 vector entries.
 * The offsets follow Arm ARM DDI 0487 M.a.a, section D1.4.1.6.
 * @param out Caller-owned stream; the caller checks stream errors.
 * @param value Raw VBAR_EL3 bits. Entries use the base in bits [63:11].
 */
static void fprint_el3_vectors(FILE *out, uint64_t value) {
    static const exception_vector_offset_t origins[] = {
        {"EL3 SP_EL0", 0x000},
        {"EL3 SP_EL3", 0x200},
        {"Lower AArch64", 0x400},
        {"Lower AArch32", 0x600},
    };
    static const exception_vector_offset_t kinds[] = {
        {"Sync", 0x000}, {"IRQ", 0x080}, {"FIQ", 0x100}, {"SError", 0x180},
    };

    /* VBAR is 2 KiB-aligned. All offsets fit within those low 11 bits. */
    uint64_t base = value & ~UINT64_C(0x7ff);
    fprintf(out, "  Vector base [63:11] = 0x%016" PRIx64 "\n", base);
    if (value & UINT64_C(0x7ff))
        fputs("  RES0 [10:0] has nonzero bits\n", out);

    const int origin_width = sizeof("Lower AArch64") - 1;
    const int offset_width = sizeof("+0x000") - 1;
    const size_t kind_count = sizeof(kinds) / sizeof(kinds[0]);

    /* Separate names and offsets into two header rows to keep columns narrow. */
    int column_width = snprintf(NULL, 0, "0x%" PRIx64, base + 0x780);
    if (column_width < offset_width)
        column_width = offset_width;

    fputs("  EL3 exception vectors (base + row offset + column offset)\n", out);
    fprintf(out, "  %-*s | %-*s", origin_width, "Origin", offset_width, "Offset");
    for (size_t i = 0; i < kind_count; i++)
        fprintf(out, " | %*s", column_width, kinds[i].label);
    fputc('\n', out);

    fprintf(out, "  %*s | %*s", origin_width, "", offset_width, "");
    for (size_t i = 0; i < kind_count; i++)
        fprintf(out, " | %*s+0x%03x", column_width - offset_width, "", kinds[i].byte_offset);
    fputc('\n', out);

    /* A full hexadecimal address takes up 18 characters including 0x. */
    const char dashes[] = "------------------";
    fprintf(out, "  %.*s-+-%.*s", origin_width, dashes, offset_width, dashes);
    for (size_t i = 0; i < kind_count; i++)
        fprintf(out, "-+-%.*s", column_width, dashes);
    fputc('\n', out);

    for (size_t i = 0; i < sizeof(origins) / sizeof(origins[0]); i++) {
        fprintf(out, "  %-*s | +0x%03x", origin_width, origins[i].label, origins[i].byte_offset);
        for (size_t j = 0; j < kind_count; j++) {
            uint64_t entry = base + origins[i].byte_offset + kinds[j].byte_offset;
            char address[sizeof("0xffffffffffffffff")];
            snprintf(address, sizeof(address), "0x%" PRIx64, entry);
            fprintf(out, " | %*s", column_width, address);
        }
        fputc('\n', out);
    }
}

int a64_fprint_system_register(FILE *out, const a64_system_register_t *reg,
                              const uint64_t *value, err_t *err) {
    if (out == NULL || !valid_selector(reg)) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 system-register selector or output stream");
        return FAILURE;
    }

    const char *name = a64_system_register_name(reg);
    if (name != NULL)
        fprintf(out, "%s (", name);
    fprint_selector(out, reg);
    fputs(name != NULL ? ")\n" : " (unnamed selector)\n", out);

    if (value != NULL) {
        fprintf(out, "Value: 0x%016" PRIx64 "\n", *value);
        switch (SYSTEM_REGISTER(reg->op0, reg->op1, reg->crn, reg->crm, reg->op2)) {
            case SELECTOR_SPSEL:
                fprint_stack_pointer_select(out, *value);
                break;
            case SELECTOR_SCTLR_EL3:
                fprint_bits(out, sctlr_el3_bits, sizeof(sctlr_el3_bits) / sizeof(sctlr_el3_bits[0]), *value);
                break;
            case SELECTOR_SCR_EL3:
                fprint_bits(out, scr_el3_bits, sizeof(scr_el3_bits) / sizeof(scr_el3_bits[0]), *value);
                break;
            case SELECTOR_SPSR_EL3:
                fprint_saved_status(out, *value);
                break;
            case SELECTOR_ELR_EL3:
                fprintf(out, "  Return address [63:0] = 0x%016" PRIx64 "\n", *value);
                break;
            case SELECTOR_VBAR_EL3:
                fprint_el3_vectors(out, *value);
                break;
            default:
                fputs("Field layout unavailable.\n", out);
                break;
        }
    }
    if (ferror(out)) {
        errno_set(err, ERR_IO, "failed to print A64 system register");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Describe the access recorded on an immediate MSR destination operand.
 *
 * @param field Operation encoded by MSR's fixed selector bits.
 * @return Write for SPSel, read/write for DAIFClr, or none for an unknown field.
 */
a64_access_t a64_pstate_field_access(a64_pstate_field_t field) {
    switch (field) {
        case A64_PSTATE_SPSEL: return A64_ACCESS_WRITE;
        case A64_PSTATE_DAIFCLR: return A64_ACCESS_READ_WRITE;
        default: return A64_ACCESS_NONE;
    }
}
