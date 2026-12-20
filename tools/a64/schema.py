# Copyright 2026 Maximilian Kallas (maxcka)
# SPDX-License-Identifier: Apache-2.0

"""Parse and validate schema-v1 through v12 decoder data before C emission.

The entry point is load_database():
    JSON file -> Python dictionaries/lists -> validate_database() -> normalized data

validate_database() first checks each encoding's own metadata, then walks the
dispatch tree to check how the encodings fit together. A valid descriptor on
its own can still conflict with its ancestors or overlap another descriptor.

Here a "recipe" is a dictionary describing how the C decoder will extract an
operand. We validate that description; we do not decode instructions here.
Operand helpers return a bit mask marking the instruction bits they consume.
Pattern helpers instead use a (mask, value) pair describing fixed bits, where
an instruction matches when (word & mask) == value.

All paths in diagnostics are JSON locations such as
$.encodings[0].operands[2].width, not filesystem paths. Validation stops at
the first error. Helpers may normalize the working copy in place, but the
caller's original document is preserved.
"""

import copy
import json
import re


# Keep these representation limits in sync with include/a64/a64.h and the
# runtime table validator. Selectors such as sf may be shared by registers;
# extraction fields and immediate/register-offset shift selectors may not.
MAX_OPERANDS = 5
MAX_ADDRESS_FIELDS = 4
MAX_TREE_DEPTH = 32
ATTRIBUTES = {"SETS_FLAGS", "BRANCH", "CONDITIONAL", "CALL", "LOAD", "STORE"}
MEMORY_ATTRIBUTES = {"ACQUIRE", "RELEASE", "EXCLUSIVE"}
ACCESS = {"read", "write", "read_write"}
# JSON may name only these handwritten hooks. The validator checks the name;
# it neither executes a hook nor accepts Python/C code from the input. Values
# are internal C symbols supplied by liba64, never strings authored by JSON.
HOOKS = {
    "validate_simd_ldp": "a64_validate_simd_ldp",
    "validate_ldr_writeback": "a64_validate_ldr_writeback",
    "validate_str_writeback": "a64_validate_str_writeback",
    "validate_move_wide": "a64_validate_move_wide",
    "validate_ldp": "a64_validate_ldp",
    "validate_stp": "a64_validate_stp",
    "validate_bitfield": "a64_validate_bitfield",
    "complete_test_bit": "a64_complete_test_bit",
    "complete_ldaxr": "a64_complete_ldaxr",
    "validate_stxr": "a64_validate_stxr",
}
EXCLUSIVE_HOOKS = {"complete_ldaxr", "validate_stxr"}


class ValidationError(ValueError):
    """An input error that can be reported without a Python traceback."""


def fail(path, message):
    """Attach a JSON location to a diagnostic."""
    raise ValidationError(f"{path}: {message}")


def object_keys(value, path, required, optional=()):
    """Reject wrong types, missing fields, and misspelled/unknown fields."""
    if not isinstance(value, dict):
        fail(path, "expected an object")
    # Dictionary keys behave like sets here: subtraction finds required keys
    # that are absent, then input keys that neither allowed set accounts for.
    missing = set(required) - value.keys()
    unknown = value.keys() - set(required) - set(optional)
    if missing:
        fail(path, f"missing fields: {', '.join(sorted(missing))}")
    if unknown:
        fail(path, f"unknown fields: {', '.join(sorted(unknown))}")


def array(value, path, nonempty=False):
    """Check a JSON array, optionally requiring at least one element."""
    if not isinstance(value, list):
        fail(path, "expected an array")
    if nonempty and not value:
        fail(path, "array must not be empty")
    return value


def integer(value, path, minimum, maximum):
    """Check a bounded integer without accepting Python's bool-as-int case."""
    # isinstance(True, int) is true in Python, but JSON true must not stand
    # in for a bit position, field width, or schema version.
    if type(value) is not int or not minimum <= value <= maximum:
        fail(path, f"expected an integer from {minimum} through {maximum}")
    return value


def hexadecimal(value, path, bits):
    """Normalize a schema hexadecimal string to a bounded Python integer."""
    if not isinstance(value, str) or not re.fullmatch(r"0x[0-9a-fA-F]+", value):
        fail(path, "expected a hexadecimal string beginning with 0x")
    return integer(int(value, 16), path, 0, (1 << bits) - 1)


def choice(value, path, choices):
    """Check a symbolic enum before using it as a dictionary or set key."""
    if not isinstance(value, str) or value not in choices:
        fail(path, f"expected one of: {', '.join(sorted(choices))}")
    return value


def identifier(value, path, uppercase=True):
    """Check schema spelling and reserve the C enum sentinel names."""
    # Opcodes/encoding IDs use uppercase; node names use lowercase. Each
    # underscore must separate nonempty groups, and names start with a letter.
    pattern = r"[A-Z][A-Z0-9]*(?:_[A-Z0-9]+)*" if uppercase else r"[a-z][a-z0-9]*(?:_[a-z0-9]+)*"
    if not isinstance(value, str) or not re.fullmatch(pattern, value):
        fail(path, "expected an uppercase identifier" if uppercase else
             "expected a lowercase identifier")
    if uppercase and value in {"INVALID", "COUNT"}:
        # These suffixes belong to the generated enum's sentinel members.
        fail(path, f"reserved generated identifier {value}")
    return value


def field(recipe, path, width=None):
    """Return the mask occupied by one contiguous instruction field.

    recipe['width'] is the authored size. The optional width argument imposes
    a kind-specific size, such as 5 bits for registers or 4 for conditions.
    """
    lsb = integer(recipe['lsb'], f"{path}.lsb", 0, 31)
    size = integer(recipe['width'], f"{path}.width", 1, 32)
    if lsb + size > 32:
        fail(path, "field extends beyond the 32-bit instruction")
    if width is not None and size != width:
        fail(path, f"field width must be {width}")
    # Build `size` low one-bits, then move them to the field's position.
    # For Rn at bits 9:5: size=5, lsb=5 -> 0b11111 << 5 -> 0x000003e0.
    return ((1 << size) - 1) << lsb


def disjoint(first, second, path):
    """Combine independent extraction fields, rejecting shared bits."""
    # AND exposes any bit used by both recipes; OR accumulates their usage
    # so a later operand can be checked against everything seen so far.
    if first & second:
        fail(path, "overlapping operand fields or shift selectors")
    return first | second


def register(recipe, path, extra=()):
    """Validate a register recipe and return its register-number field mask.

    extra lists additional required keys supplied by the enclosing context.
    A standalone register operand also has kind/access; a nested memory base
    has only the register recipe. Both use the same validation below.
    """
    object_keys(recipe, path, {"lsb", "width", "width_rule", "reg31"} | set(extra))
    choice(recipe['width_rule'], f"{path}.width_rule", {"32", "64", "sf"})
    choice(recipe['reg31'], f"{path}.reg31", {"general", "sp", "zero"})
    # Exclude the shared sf width selector from the returned mask, matching
    # the C validator: Rd and Rn can both use sf without their number fields
    # overlapping. This mask accounts for the five register-number bits only.
    return field(recipe, path, 5)


def selector(recipe, path, maximum, minimum=1):
    """Normalize a one-bit selector and check its permitted shift-amount range."""
    object_keys(recipe, path, {"mask", "amount"})
    mask = hexadecimal(recipe['mask'], f"{path}.mask", 32)
    # x & (x - 1) clears x's lowest set bit. A nonzero mask represents exactly
    # one bit only when clearing that bit leaves zero.
    if not mask or mask & (mask - 1):
        fail(path, "shift selector must contain exactly one bit")
    recipe['mask'] = mask
    integer(recipe['amount'], f"{path}.amount", minimum, maximum)
    return mask


def immediate(recipe, path, extra=()):
    """Normalize integer defaults and return the field plus selector bits.

    Like register(), extra permits context keys such as kind/access. The same
    integer recipe is used for ordinary immediates, branch displacements, and
    immediate memory offsets.
    """
    object_keys(recipe, path, {"lsb", "width"} | set(extra),
                {"signed", "left_shift", "conditional_shift"})
    used = field(recipe, path)
    # Make optional defaults explicit for the future emitter. setdefault()
    # leaves an authored value intact so it is still validated below.
    recipe.setdefault('signed', False)
    recipe.setdefault('left_shift', 0)
    if type(recipe['signed']) is not bool:
        fail(f"{path}.signed", "expected a boolean")
    shift = integer(recipe['left_shift'], f"{path}.left_shift", 0, 62)
    if 'conditional_shift' in recipe:
        # For ADD/SUB immediate, sh at bit 22 selects an extra shift of 12.
        # That selector must not overlap imm12 or another operand's field.
        selected = selector(recipe['conditional_shift'], f"{path}.conditional_shift", 62)
        used = disjoint(used, selected, path)
        # Check the largest result, when the selector is set: the conditional
        # amount adds to the fixed shift rather than replacing it.
        shift += recipe['conditional_shift']['amount']
    # The current C extractor/validator limits the transformed field to 63
    # bits for both signed and unsigned recipes. Preserve that runtime limit.
    if recipe['width'] + shift > 63:
        fail(path, "immediate transformation exceeds the runtime 63-bit limit")
    return used


def memory(recipe, path, version):
    """Validate an address recipe and return its base/offset/selector bits.

    One memory operand combines multiple fields, e.g. [Rn, #imm12]. Its access
    describes the memory read/write; base_access separately records whether
    the address register is updated by pre/post-index writeback.
    """
    object_keys(recipe, path, {"kind", "access", "mode", "access_width",
                               "base_access", "base", "offset"})
    mode = choice(recipe['mode'], f"{path}.mode", {"offset", "pre_index", "post_index"})
    # Transfer width describes the data read or written, not the width of the
    # base register or the number of bits encoding an offset.
    width = integer(recipe['access_width'], f"{path}.access_width", 8, 256 if version >= 8 else 128)
    if width not in ({8, 16, 32, 64, 128, 256} if version >= 8 else {8, 16, 32, 64, 128}):
        fail(f"{path}.access_width", "expected 8, 16, 32, 64, or 128" +
             (", or 256" if version >= 8 else ""))
    # [Rn, offset] reads Rn; [Rn, offset]! and [Rn], offset also write Rn.
    base_access = 'read' if mode == 'offset' else 'read_write'
    choice(recipe['base_access'], f"{path}.base_access", {base_access})
    base_bits = register(recipe['base'], f"{path}.base")
    offset = recipe['offset']
    offset_path = f"{path}.offset"
    if not isinstance(offset, dict) or 'kind' not in offset:
        fail(offset_path, "expected an object with a kind")
    kinds = {"immediate", "register", "none"} if version >= 12 else {"immediate", "register"}
    kind = choice(offset['kind'], f"{offset_path}.kind", kinds)
    if kind == 'none':
        object_keys(offset, offset_path, {'kind'})
        if mode != 'offset':
            fail(offset_path, 'base-only memory cannot use writeback')
        return base_bits
    if kind == 'immediate':
        offset_bits = immediate(offset, offset_path, {'kind'})
    else:
        # Register offsets carry Rm, a fixed extension, and a scale selector.
        # For the supported 64-bit LDR Xm form, S selects LSL #0 or LSL #3.
        if mode != 'offset':
            fail(offset_path, "pre/post-index mode requires an immediate offset")
        object_keys(offset, offset_path, {"kind", "register", "extend", "scaled_shift"})
        choice(offset['extend'], f"{offset_path}.extend", {"uxtw", "lsl", "sxtw", "sxtx"})
        offset_bits = register(offset['register'], f"{offset_path}.register")
        # Byte transfers have effective shift zero for both S values. Only
        # v7 admits this amount; v1–v6 retain their positive-scale contract.
        selected = selector(offset['scaled_shift'], f"{offset_path}.scaled_shift", 4,
                            minimum=0 if version >= 7 else 1)
        offset_bits = disjoint(offset_bits, selected, offset_path)
    # Check inside this composite operand now; operand()'s caller will also
    # check the returned mask against other operands such as Rt.
    return disjoint(base_bits, offset_bits, path)


def shifted_register(recipe, path):
    """Validate a v2 register/shift/amount operand and return its used bits.

    The selector uses the A64 two-bit LSL/LSR/ASR/ROR mapping; allowed_shifts
    limits it per encoding. Runtime decoding rejects disallowed selectors and
    amounts at least as large as the selected register width. These are word
    constraints, distinct from the metadata consistency checked here.
    """
    object_keys(recipe, path, {'kind', 'access', 'register', 'shift', 'amount',
                              'allowed_shifts'})
    choice(recipe['access'], f'{path}.access', {'read'})
    used = register(recipe['register'], f'{path}.register')
    for name, width in (('shift', 2), ('amount', 6)):
        location = recipe[name]
        object_keys(location, f'{path}.{name}', {'lsb', 'width'})
        used = disjoint(used, field(location, f'{path}.{name}', width), path)
    seen = set()
    for shift in array(recipe['allowed_shifts'], f'{path}.allowed_shifts', True):
        choice(shift, f'{path}.allowed_shifts', {'lsl', 'lsr', 'asr', 'ror'})
        if shift in seen:
            fail(path, 'duplicate allowed shift')
        seen.add(shift)
    return used


def address_operand(recipe, path):
    """Validate v3 signed split fields, byte scaling, and the PC/page base.

    Array order describes significance, not instruction-bit order: the first
    field supplies the low bits. All source fields are disjoint and together
    fit a 32-bit integer before sign extension. Scaling must fit signed output.
    Return the source-bit mask for cross-operand and ancestor checks.
    """
    object_keys(recipe, path, {'kind', 'access', 'fields', 'left_shift', 'base'})
    choice(recipe['access'], f'{path}.access', {'read'})
    choice(recipe['base'], f'{path}.base', {'instruction', 'page'})
    parts = array(recipe['fields'], f'{path}.fields', True)
    if len(parts) > MAX_ADDRESS_FIELDS:
        fail(path, f'address permits at most {MAX_ADDRESS_FIELDS} fields')
    used = 0
    width = 0
    for index, part in enumerate(parts):
        location = f'{path}.fields[{index}]'
        object_keys(part, location, {'lsb', 'width'})
        used = disjoint(used, field(part, location), location)
        width += part['width']
    if width > 32:
        fail(path, 'combined address field exceeds 32 bits')
    shift = integer(recipe['left_shift'], f'{path}.left_shift', 0, 62)
    if width + shift > 63:
        fail(path, 'address transformation exceeds the runtime 63-bit limit')
    return used


def shifted_immediate(recipe, path):
    """Validate a v4 unsigned literal plus a scaled LSL selector.

    Preserve the literal and bit count separately; scaling here applies only
    to the selector, not to the literal. Family hooks enforce width-specific
    lane restrictions such as move-wide W shifts being limited to 0/16.
    """
    object_keys(recipe, path, {'kind', 'access', 'immediate', 'shift', 'shift_scale'})
    choice(recipe['access'], f'{path}.access', {'read'})
    for name in ('immediate', 'shift'):
        object_keys(recipe[name], f'{path}.{name}', {'lsb', 'width'})
    used = field(recipe['immediate'], f'{path}.immediate')
    used = disjoint(used, field(recipe['shift'], f'{path}.shift'), path)
    width = integer(recipe['shift']['width'], f'{path}.shift.width', 1, 6)
    scale = integer(recipe['shift_scale'], f'{path}.shift_scale', 1, 63)
    if ((1 << width) - 1) * scale > 63:
        fail(path, 'scaled shift selector exceeds 63 bits')
    return used


def bitmask_immediate(recipe, path):
    """Validate logical-mask selectors and return their disjoint source bits.

    N:NOT(imms) and immr describe a rotated/repeated one-run rather than an
    integer literal. The runtime expands it into unsigned storage. Shared sf
    may select register and mask widths but cannot also be an extraction field.
    """
    object_keys(recipe, path, {'kind', 'access', 'width_rule', 'n', 'immr', 'imms'})
    choice(recipe['access'], f'{path}.access', {'read'})
    choice(recipe['width_rule'], f'{path}.width_rule', {'32', '64', 'sf'})
    used = 0
    for name, width in (('n', 1), ('immr', 6), ('imms', 6)):
        object_keys(recipe[name], f'{path}.{name}', {'lsb', 'width'})
        used = disjoint(used, field(recipe[name], f'{path}.{name}', width), path)
    if recipe['width_rule'] == 'sf' and used & (1 << 31):
        fail(path, 'bitmask field overlaps the sf width selector')
    return used


def extended_register(recipe, path):
    """Validate a fixed arithmetic extension followed by an encoded bit shift.

    Descriptor patterns fix the extension selector; the recipe carries its
    identity and consumes only register/amount fields. Runtime rejects shifts
    5..7. ZR is the only special arithmetic source-register interpretation.
    """
    object_keys(recipe, path, {'kind', 'access', 'register', 'extend', 'amount'})
    choice(recipe['access'], f'{path}.access', {'read'})
    used = register(recipe['register'], f'{path}.register')
    choice(recipe['register']['reg31'], f'{path}.register.reg31', {'zero'})
    choice(recipe['extend'], f'{path}.extend',
           {'uxtb', 'uxth', 'uxtw', 'uxtx', 'sxtb', 'sxth', 'sxtw', 'sxtx'})
    object_keys(recipe['amount'], f'{path}.amount', {'lsb', 'width'})
    used = disjoint(used, field(recipe['amount'], f'{path}.amount', 3), path)
    if recipe['register']['width_rule'] == 'sf' and used & (1 << 31):
        fail(path, 'extended-register field overlaps the sf width selector')
    return used


def simd_register(recipe, path):
    """Validate a fixed scalar/vector view and return its number-field bits.

    SIMD register 31 is ordinary. No GPR width selector or reg31 rule is accepted.
    Vector lane count follows from total/element width; lane-indexed operands
    need their own future recipe when an implemented instruction requires them.
    """
    object_keys(recipe, path, {'kind', 'access', 'lsb', 'width', 'view',
                               'register_width', 'element_width'})
    used = field(recipe, path, 5)
    view = choice(recipe['view'], f'{path}.view', {'scalar', 'vector'})
    width = integer(recipe['register_width'], f'{path}.register_width', 8, 128)
    element = integer(recipe['element_width'], f'{path}.element_width', 8, 128)
    if view == 'scalar':
        valid = width in {8, 16, 32, 64, 128} and element == width
    else:
        valid = width in {64, 128} and element in {8, 16, 32, 64} and element < width
    if not valid:
        fail(path, 'invalid SIMD register view/arrangement')
    return used


def simd_modified_immediate(recipe, path):
    """Validate split imm8 and a fixed non-FP AdvSIMDExpandImm transformation.

    Selector values belong to descriptors, so invalid cmode/op combinations
    never become runtime transformations. Return only the two literal fields;
    the node/descriptor masks supply the arrangement, modifier, and inversion.
    """
    object_keys(recipe, path, {'kind', 'access', 'low', 'high', 'mode',
                               'element_width', 'shift', 'invert'})
    choice(recipe['access'], f'{path}.access', {'read'})
    for name in ('low', 'high'):
        object_keys(recipe[name], f'{path}.{name}', {'lsb', 'width'})
    used = disjoint(field(recipe['low'], f'{path}.low', 5),
                    field(recipe['high'], f'{path}.high', 3), path)
    mode = choice(recipe['mode'], f'{path}.mode', {'lsl', 'msl', 'byte_mask'})
    width = integer(recipe['element_width'], f'{path}.element_width', 8, 64)
    shift = integer(recipe['shift'], f'{path}.shift', 0, 24)
    if type(recipe['invert']) is not bool:
        fail(f'{path}.invert', 'expected a boolean')
    invert = recipe['invert']
    if mode == 'lsl':
        valid = (width == 8 and shift == 0 and not invert or
                 width in {16, 32} and shift < width and shift % 8 == 0)
    elif mode == 'msl':
        valid = width == 32 and shift in {8, 16}
    else:
        valid = width == 64 and shift == 0 and not invert
    if not valid:
        fail(path, 'invalid SIMD immediate transformation')
    return used


def operand(recipe, path, version, local_pattern):
    """Return variable extraction bits, resolving literals from the local pattern."""
    if not isinstance(recipe, dict) or 'kind' not in recipe or 'access' not in recipe:
        fail(path, "expected an operand object with kind and access")
    choice(recipe['access'], f"{path}.access", ACCESS)
    kinds = {"register", "immediate", "branch_target", "condition", "memory"}
    if version >= 2:
        kinds.add('shifted_register')
    if version >= 3:
        kinds.add('address')
    if version >= 4:
        kinds.add('shifted_immediate')
    if version >= 5:
        kinds.add('bitmask_immediate')
    if version >= 6:
        kinds.add('extended_register')
    if version >= 8:
        kinds.add('simd_register')
    if version >= 9:
        kinds.add('simd_modified_immediate')
    if version >= 10:
        kinds.update({'system_register', 'pstate_field'})
    if version >= 11:
        kinds.update({'control_register', 'fixed_immediate'})
    kind = choice(recipe['kind'], f"{path}.kind", kinds)
    if kind == 'control_register':
        object_keys(recipe, path, {'kind', 'access', 'lsb', 'width'})
        choice(recipe['access'], f'{path}.access', {'read'})
        return field(recipe, path, 4)
    if kind == 'fixed_immediate':
        object_keys(recipe, path, {'kind', 'access', 'lsb', 'width'})
        choice(recipe['access'], f'{path}.access', {'read'})
        bits = field(recipe, path)
        mask, value = local_pattern
        if (bits & mask) != bits:
            fail(path, 'immediate must be fixed by the encoding mask')
        # The descriptor already checks these bits. Preserve their value as a
        # structured immediate without marking it as variable extraction.
        recipe['literal'] = (value & bits) >> recipe['lsb']
        return 0
    if kind == 'system_register':
        object_keys(recipe, path, {'kind', 'access', 'lsb', 'width'})
        choice(recipe['access'], f'{path}.access', {'read', 'write'})
        return field(recipe, path, 15)
    if kind == 'pstate_field':
        object_keys(recipe, path, {'kind', 'access', 'field'})
        target = choice(recipe['field'], f'{path}.field', {'spsel', 'daifclr'})
        access = 'write' if target == 'spsel' else 'read_write'
        choice(recipe['access'], f'{path}.access', {access})
        # The descriptor fixes op1:op2. Only the separate immediate uses bits.
        return 0
    if kind == 'simd_modified_immediate':
        return simd_modified_immediate(recipe, path)
    if kind == 'simd_register':
        return simd_register(recipe, path)
    if kind == 'extended_register':
        return extended_register(recipe, path)
    if kind == 'bitmask_immediate':
        return bitmask_immediate(recipe, path)
    if kind == 'shifted_immediate':
        return shifted_immediate(recipe, path)
    if kind == 'address':
        return address_operand(recipe, path)
    if kind == 'shifted_register':
        return shifted_register(recipe, path)
    if kind == 'register':
        return register(recipe, path, {'kind', 'access'})
    if kind in {'immediate', 'branch_target'}:
        # A branch's PC-relative interpretation is handled during decoding.
        # Its metadata uses the same signed/scaled integer field checks here.
        return immediate(recipe, path, {'kind', 'access'})
    if kind == 'condition':
        object_keys(recipe, path, {'kind', 'access', 'lsb', 'width'})
        return field(recipe, path, 4)
    return memory(recipe, path, version)


def pattern(recipe, path):
    """Normalize a mask/value pair and reject impossible local patterns."""
    mask = hexadecimal(recipe['mask'], f"{path}.mask", 32)
    value = hexadecimal(recipe['value'], f"{path}.value", 32)
    if not mask:
        fail(path, "empty pattern mask")
    # Value may specify ones only where the mask fixes a bit. Otherwise no
    # instruction could satisfy (word & mask) == value.
    if value & ~mask:
        fail(path, "value contains bits outside its mask")
    recipe['mask'], recipe['value'] = mask, value
    return mask, value


def overlap(first, second):
    """Return whether two (mask, value) pairs accept any common word.

    XOR marks where the values disagree; AND with both masks keeps only
    disagreements on bits that BOTH patterns constrain. With no such
    disagreement, at least one word can satisfy both patterns.
    """
    return ((first[1] ^ second[1]) & (first[0] & second[0])) == 0


def combine(parent, local, path):
    """Accumulate the constraints along a dispatch path."""
    if not overlap(parent, local):
        fail(path, "pattern conflicts with its ancestors")
    # Once shared fixed bits agree, union both masks and values. A child may
    # specify only its own bits; this effective pair includes its ancestors.
    return parent[0] | local[0], parent[1] | local[1]


def unique_pattern(pattern_value, previous, path):
    """Reject ambiguity without depending on the authored table order."""
    # previous contains (effective pattern, diagnostic path) pairs for this
    # sibling list or leaf only. Retain paths to identify both conflicting entries.
    for other, other_path in previous:
        if overlap(pattern_value, other):
            fail(path, f"pattern overlaps {other_path}")
    previous.append((pattern_value, path))


def validate_database(document):
    """Return normalized data without modifying the caller's JSON objects.

    Hex strings become integers and immediate defaults become explicit.
    Array order and authored dispatch structure are preserved for emission.
    This checks metadata and example membership, not instruction semantics or
    example assembly spelling; those require decoder/assembler comparisons.

    There are three passes: declare opcodes, validate/index encoding entries,
    and traverse dispatch nodes to resolve encoding references. Indexing all
    entries first allows leaves to reference any entry regardless of order.
    """
    # Helpers replace hex strings and insert defaults into this working copy.
    # A failure must not leave the caller with a partially normalized input.
    document = copy.deepcopy(document)
    object_keys(document, '$', {'schema_version', 'opcodes', 'encodings', 'roots'})
    version = integer(document['schema_version'], '$.schema_version', 1, 12)
    allowed_attrs = ATTRIBUTES | MEMORY_ATTRIBUTES if version >= 12 else ATTRIBUTES
    allowed_hooks = HOOKS.keys() if version >= 12 else HOOKS.keys() - EXCLUSIVE_HOOKS
    # Pass 1: establish the legal opcode names before checking descriptors.
    opcodes = set()
    for index, name in enumerate(array(document['opcodes'], '$.opcodes', True)):
        path = f"$.opcodes[{index}]"
        identifier(name, path)
        if name in opcodes:
            fail(path, f"duplicate opcode {name}")
        opcodes.add(name)

    # Pass 2: validate each descriptor locally and index it for tree traversal.
    # Map ID -> (normalized entry, JSON path, local pattern, used operand bits).
    # The map is temporary bookkeeping; document retains the authored order.
    encodings = {}
    # Schema v1 forbids repeated words across all examples, even if addresses
    # or assembly strings differ. This set is global to the input database.
    example_words = set()
    for index, entry in enumerate(array(document['encodings'], '$.encodings', True)):
        path = f"$.encodings[{index}]"
        object_keys(entry, path, {'id', 'opcode', 'mask', 'value', 'attributes', 'operands'},
                    {'hook', 'examples'})
        name = identifier(entry['id'], f"{path}.id")
        if name in encodings:
            fail(path, f"duplicate encoding {name}")
        choice(entry['opcode'], f"{path}.opcode", opcodes)
        local = pattern(entry, path)
        attributes = array(entry['attributes'], f"{path}.attributes")
        seen_attributes = set()
        for attr in attributes:
            choice(attr, f"{path}.attributes", allowed_attrs)
            if attr in seen_attributes:
                fail(path, f"duplicate attribute {attr}")
            seen_attributes.add(attr)
        if 'hook' in entry:
            choice(entry['hook'], f"{path}.hook", allowed_hooks)
        # Combine each operand's usage mask to detect overlap between recipes.
        # Fixed-bit overlap is checked later, once ancestor masks are known.
        operands = array(entry['operands'], f"{path}.operands")
        if len(operands) > MAX_OPERANDS:
            fail(path, f"operand count exceeds A64_MAX_OPERANDS ({MAX_OPERANDS})")
        used = 0
        for number, recipe in enumerate(operands):
            operand_path = f"{path}.operands[{number}]"
            used = disjoint(used, operand(recipe, operand_path, version, local), operand_path)
        # Check example shape and uniqueness now. Matching the word against
        # the full encoding path must wait for the dispatch traversal below.
        for number, example in enumerate(array(entry.get('examples', []), f"{path}.examples")):
            example_path = f"{path}.examples[{number}]"
            object_keys(example, example_path, {'word', 'address', 'assembly'})
            word = hexadecimal(example['word'], f"{example_path}.word", 32)
            example['word'] = word
            example['address'] = hexadecimal(example['address'], f"{example_path}.address", 64)
            if not isinstance(example['assembly'], str) or not example['assembly'].strip():
                fail(f"{example_path}.assembly", "expected nonempty assembly text")
            if word in example_words:
                fail(example_path, "duplicate or contradictory example word")
            example_words.add(word)
        encodings[name] = (entry, path, local, used)

    # Pass 3: these sets span the whole tree. Node names must be unique, and
    # every encoding must be referenced exactly once, even across different roots.
    seen_names = set()
    referenced = set()

    def visit(nodes, parent, path, depth):
        """Validate one sibling list, then recurse into its children.

        parent is the accumulated (mask, value) of all ancestors. This nested
        function shares the encoding index and global uniqueness sets above;
        previous_nodes/previous_entries belong only to the current sibling list
        or leaf. Recursion validates the schema tree, not an instruction word.
        """
        if depth >= MAX_TREE_DEPTH:
            fail(path, f"tree exceeds runtime depth limit ({MAX_TREE_DEPTH})")
        previous_nodes = []
        for index, node in enumerate(array(nodes, path, True)):
            node_path = f"{path}[{index}]"
            object_keys(node, node_path, {'name', 'mask', 'value'}, {'children', 'encodings'})
            name = identifier(node['name'], f"{node_path}.name", uppercase=False)
            if name in seen_names:
                fail(node_path, f"duplicate node name {name}")
            seen_names.add(name)
            # Equal presence means both keys exist or neither exists. A node
            # must be either a branch with children or a leaf with encoding IDs.
            if ('children' in node) == ('encodings' in node):
                fail(node_path, "node needs exactly one of children or encodings")
            # Siblings must be unambiguous after adding their shared ancestors.
            # Version 1 rejects overlapping nodes even if descendants could
            # distinguish them: dispatch must choose a unique node first.
            effective = combine(parent, pattern(node, node_path), node_path)
            unique_pattern(effective, previous_nodes, node_path)
            if 'children' in node:
                visit(node['children'], effective, f"{node_path}.children", depth + 1)
                continue
            # This is a leaf. Resolve its IDs to the descriptors indexed in
            # pass 2, then check their complete root-to-descriptor patterns.
            previous_entries = []
            for number, name in enumerate(array(node['encodings'], f"{node_path}.encodings", True)):
                ref_path = f"{node_path}.encodings[{number}]"
                choice(name, ref_path, encodings)
                if name in referenced:
                    fail(ref_path, f"encoding {name} referenced more than once")
                referenced.add(name)
                entry, entry_path, local, used = encodings[name]
                combined = combine(effective, local, ref_path)
                unique_pattern(combined, previous_entries, ref_path)
                # An extracted field cannot also be fixed by this descriptor
                # or any ancestor. combined[0] is the complete fixed-bit mask.
                if used & combined[0]:
                    fail(entry_path, "operand extracts a fixed instruction bit")
                for example in entry.get('examples', []):
                    if example['word'] & combined[0] != combined[1]:
                        fail(entry_path, "example word does not match its encoding and dispatch path")

    # (0, 0) fixes no bits, so every root begins with an unconstrained parent.
    visit(document['roots'], (0, 0), '$.roots', 0)
    # Duplicate references were rejected during traversal. This final check
    # catches declared encodings that never appeared in any leaf.
    missing = encodings.keys() - referenced
    if missing:
        fail('$.encodings', f"unreferenced encodings: {', '.join(sorted(missing))}")
    return document


def unique_keys(pairs):
    """Keep JSON from silently discarding duplicate object members."""
    # json.load passes raw key/value pairs before constructing a dictionary.
    # Once converted to a normal dict, an earlier duplicate would be lost.
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValidationError(f"duplicate JSON object key {key!r}")
        result[key] = value
    return result


def invalid_constant(value):
    """Reject Python's nonstandard JSON NaN/Infinity extensions."""
    raise ValidationError(f"invalid JSON constant {value}")


def load_database(path):
    """Read strict UTF-8 JSON and return validated, normalized schema data."""
    # JSON parsing hooks enforce syntax rules before schema validation starts.
    # Syntax errors retain the standard parser's line/column diagnostics;
    # schema errors add the logical JSON paths built by validate_database().
    with open(path, encoding='utf-8') as source:
        document = json.load(source, object_pairs_hook=unique_keys,
                             parse_constant=invalid_constant)
    return validate_database(document)
