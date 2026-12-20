CC = gcc
CFLAGS = -Wall -Wextra -g3 -I../../../include
LDFLAGS = -L../../../lib -lbase
PROGS = test_log test_text
LIBS = ../../../lib/libbase.a
HEADERS = $(wildcard ../../../include/base/*.h ../../../include/base/internal/*.h)

.PHONY: all clean

all: $(PROGS)

%: %.c $(LIBS) $(HEADERS)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f $(PROGS)
