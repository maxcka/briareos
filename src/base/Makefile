# Copyright 2026 Maximilian Kallas (maxcka)
# SPDX-License-Identifier: Apache-2.0

CC = gcc
AR = ar
CFLAGS = -Wall -Wextra -g3 -I../../include
ARFLAGS = rcs
SRC = error.c log.c text.c
OBJ = $(SRC:.c=.o)
LIB = ../../lib/libbase.a

all: $(LIB)

$(LIB): $(OBJ)
	mkdir -p $(@D)
	$(AR) $(ARFLAGS) $@ $^

%.o: %.c $(wildcard ../../include/base/*.h ../../include/base/internal/*.h)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJ) $(LIB)
