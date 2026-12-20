CC = gcc
CFLAGS = -Wall -Wextra -g3 -I../../../include
LDFLAGS = -L../../../lib -la64 -lbase
PROGS = test_decoder test_flow test_formatter test_table_validation test_decoder_tables test_compare_shift \
	test_exclusive_memory \
	test_indexed_memory test_register_offset test_ids test_unscaled \
	test_register_branch test_address test_move_wide test_pair test_survey_workload test_nop test_system_access test_system_operations \
	test_narrow_memory test_logical_register test_logical_immediate test_bitfield test_test_bit test_extended_register test_conditional_select test_multiply test_unsigned_multiply test_division test_signed_word test_simd test_simd_memory test_simd_pair test_fp_move test_fp_arithmetic test_fp_conversion test_simd_immediate test_simd_add test_simd_widen
LIBS = ../../../lib/liba64.a ../../../lib/libbase.a
GENERATED_HEADERS = ../../../include/a64/internal/generated/a64_tables.h \
	generated_vectors.h
DECODER_HEADERS = $(wildcard ../../../include/a64/*.h ../../../include/a64/generated/*.h ../../../include/a64/internal/*.h \
	../../../include/a64/internal/generated/*.h ../../../include/base/*.h)
LEGACY_OUTPUTS = test_generated_decoder generated_decoder.o test_indexed_str

.PHONY: all clean clean_legacy

all: $(PROGS) clean_legacy

# This test uses the same library entry point and tables as the CLI.
test_decoder_tables: test_decoder_tables.c $(GENERATED_HEADERS) $(DECODER_HEADERS) $(LIBS)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

test_survey_workload: test_survey_workload.c ../../../examples/instruction_survey/workload.c
	$(CC) $(CFLAGS) -o $@ $<

%: %.c $(LIBS) $(DECODER_HEADERS)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

clean_legacy:
	rm -f $(LEGACY_OUTPUTS)

clean:
	rm -f $(PROGS) $(LEGACY_OUTPUTS)
