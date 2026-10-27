CC = gcc
CFLAGS = -Wall -Wextra -g3 -I../../../include
LDFLAGS = -L../../../lib -lloader -la64 -lbase
PROGS = test_function_disassembly test_read test_symbol_filters test_address test_disassemble test_completion test_input
LIBS = ../../../lib/libloader.a ../../../lib/liba64.a ../../../lib/libbase.a
HEADERS = $(wildcard ../../../include/cli/internal/*.h) ../../../include/loader/loader.h \
	../../../include/a64/a64.h ../../../include/a64/generated/a64_ids.h

.PHONY: all clean

all: $(PROGS)

test_disassemble: test_disassemble.c ../../../src/cli/disassemble.c ../../../src/cli/address.c ../../../src/cli/interrupt.c $(HEADERS) $(LIBS)
	$(CC) $(CFLAGS) -o $@ test_disassemble.c ../../../src/cli/disassemble.c ../../../src/cli/address.c ../../../src/cli/interrupt.c $(LDFLAGS)

test_completion: test_completion.c ../../../src/cli/completion.c ../../../src/cli/commands.c ../../../src/cli/address.c $(HEADERS) $(LIBS)
	$(CC) $(CFLAGS) -o $@ test_completion.c ../../../src/cli/completion.c ../../../src/cli/commands.c ../../../src/cli/address.c $(LDFLAGS) -ledit

test_input: test_input.c ../../../src/cli/input.c ../../../src/cli/interrupt.c $(HEADERS) $(LIBS)
	$(CC) $(CFLAGS) -o $@ test_input.c ../../../src/cli/input.c ../../../src/cli/interrupt.c $(LDFLAGS)

test_address: test_address.c ../../../src/cli/address.c $(HEADERS) $(LIBS)
	$(CC) $(CFLAGS) -o $@ test_address.c ../../../src/cli/address.c $(LDFLAGS)

test_symbol_filters: test_symbol_filters.c ../../../src/cli/symbols.c ../../../src/cli/address.c ../../../src/cli/interrupt.c $(HEADERS) $(LIBS)
	$(CC) $(CFLAGS) -o $@ test_symbol_filters.c ../../../src/cli/symbols.c ../../../src/cli/address.c ../../../src/cli/interrupt.c $(LDFLAGS)

test_read: test_read.c ../../../src/cli/read.c ../../../src/cli/interrupt.c $(HEADERS) $(LIBS)
	$(CC) $(CFLAGS) -o $@ test_read.c ../../../src/cli/read.c ../../../src/cli/interrupt.c $(LDFLAGS)

test_function_disassembly: test_function_disassembly.c ../../../src/cli/disassemble.c ../../../src/cli/address.c ../../../src/cli/interrupt.c $(HEADERS) $(LIBS)
	$(CC) $(CFLAGS) -o $@ test_function_disassembly.c ../../../src/cli/disassemble.c ../../../src/cli/address.c ../../../src/cli/interrupt.c $(LDFLAGS)

clean:
	rm -f $(PROGS)
