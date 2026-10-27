CC = gcc
CFLAGS = -Wall -Wextra -g3 -D_FILE_OFFSET_BITS=64 -I../../../include
LDFLAGS = -L../../../lib -lloader -lbase
SRC = test_inspect.c test_loader.c test_symbols.c test_symbol_lookup.c test_instruction_fetch.c test_reads.c test_loader_audit.c
#OBJ = $(SRC:.c=.o)
PROG = $(SRC:.c=) test_loader_faults
LIBS = ../../../lib/libloader.a ../../../lib/libbase.a


.PHONY: all clean

all: $(PROG)

$(SRC:.c=): %: %.c $(LIBS) ../../../include/loader/loader.h ../../../include/loader/internal/loader_internal.h ../../../include/base/error.h
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

FAULT_WRAPS = -Wl,--wrap=malloc,--wrap=calloc,--wrap=strdup,--wrap=free \
	-Wl,--wrap=open64,--wrap=close,--wrap=fstat64,--wrap=pread64

test_loader_faults: test_loader_faults.c $(LIBS) ../../../include/loader/loader.h
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS) $(FAULT_WRAPS)

clean:
	rm -f $(PROG)
