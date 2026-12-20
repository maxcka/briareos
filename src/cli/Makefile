# Copyright 2026 Maximilian Kallas (maxcka)
# SPDX-License-Identifier: Apache-2.0

CC = gcc
AR = ar
CFLAGS = -Wall -Wextra -g3 -I../../include
LDFLAGS = -L../../lib -lanalysis -lloader -la64 -lbase
LDFLAGS += -ledit
SRC = main.c editor.c splash.c disassemble.c cfg.c cfg_options.c cfg_graph.c imports.c pager.c help.c history.c commands.c completion.c address.c read.c symbols.c input.c interrupt.c
OBJ = $(SRC:.c=.o)
PROG = ../../briareos
LIBS = ../../lib/libanalysis.a ../../lib/libloader.a ../../lib/liba64.a ../../lib/libbase.a

all: $(PROG)

$(PROG): $(OBJ) $(LIBS)
	$(CC) $(OBJ) -o $@ $(LDFLAGS)

%.o: %.c $(wildcard ../../include/cli/internal/*.h) ../../include/loader/loader.h \
	../../include/base/error.h ../../include/base/log.h ../../include/a64/a64.h \
	../../include/a64/generated/a64_ids.h ../../include/a64/flow.h ../../include/analysis/cfg.h \
	$(wildcard ../../include/base/internal/*.h)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJ) $(PROG)
