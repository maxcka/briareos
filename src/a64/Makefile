# Copyright 2026 Maximilian Kallas (maxcka)
# SPDX-License-Identifier: Apache-2.0

CC = gcc
AR = ar
CFLAGS = -Wall -Wextra -g3 -I../../include
ARFLAGS = rcs
SRC = decoder.c flow.c formatter.c a64_hooks.c a64_table_validation.c simd_immediate.c \
	system_registers.c \
	generated/a64_tables.c generated/a64_tables_data_processing_immediate.c \
	generated/a64_tables_branch_system.c generated/a64_tables_load_store.c \
	generated/a64_tables_data_processing_register.c generated/a64_tables_simd_fp.c \
	generated/a64_tables_reserved.c
OBJ = $(SRC:.c=.o)
HEADERS = $(wildcard ../../include/a64/*.h ../../include/a64/generated/*.h ../../include/a64/internal/*.h \
	../../include/a64/internal/generated/*.h \
	../../include/base/*.h)
LIB = ../../lib/liba64.a
LEGACY_OBJ = a64_tables.o a64_tables_data_processing_immediate.o \
	a64_tables_branch_system.o a64_tables_load_store.o \
	a64_tables_data_processing_register.o

.PHONY: all clean clean_legacy

all: $(LIB) clean_legacy

# Recreate the archive so retired members cannot survive source-list changes.
$(LIB): $(OBJ) Makefile
	mkdir -p $(@D)
	rm -f $@
	$(AR) $(ARFLAGS) $@ $(OBJ)

%.o: %.c $(HEADERS)
	$(CC) $(CFLAGS) -c $< -o $@

clean_legacy:
	rm -f $(LEGACY_OBJ)

clean:
	rm -f $(OBJ) $(LEGACY_OBJ) $(LIB)
