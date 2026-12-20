# Copyright 2026 Maximilian Kallas (maxcka)
# SPDX-License-Identifier: Apache-2.0

CC = gcc
AR = ar
CFLAGS = -Wall -Wextra -g3 -I../../include
ARFLAGS = rcs
LIB = ../../lib/libanalysis.a
HEADERS = $(wildcard ../../include/analysis/*.h ../../include/a64/*.h \
	../../include/a64/generated/*.h ../../include/base/*.h ../../include/loader/*.h)

.PHONY: all clean

all: $(LIB)

$(LIB): cfg.o
	mkdir -p $(@D)
	$(AR) $(ARFLAGS) $@ $^

cfg.o: cfg.c $(HEADERS)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f cfg.o $(LIB)
