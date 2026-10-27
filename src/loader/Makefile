# Copyright 2026 Maximilian Kallas (maxcka)
# SPDX-License-Identifier: Apache-2.0

CC = gcc
AR = ar
CFLAGS = -Wall -Wextra -g3 -D_FILE_OFFSET_BITS=64 -I../../include
ARFLAGS = rcs
SRC = loader.c symbols.c inspect.c
OBJ = $(SRC:.c=.o)
LIB = ../../lib/libloader.a

all: $(LIB)

$(LIB): $(OBJ)
	mkdir -p $(@D)
	$(AR) $(ARFLAGS) $@ $^

%.o: %.c ../../include/loader/loader.h ../../include/loader/internal/loader_internal.h ../../include/base/error.h
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJ) $(LIB)
