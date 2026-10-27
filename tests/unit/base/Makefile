CC = gcc
CFLAGS = -Wall -Wextra -g3 -I../../../include
LDFLAGS = -L../../../lib -lbase
PROGS = test_log
LIBS = ../../../lib/libbase.a
HEADERS = ../../../include/base/log.h ../../../include/base/error.h

.PHONY: all clean

all: $(PROGS)

%: %.c $(LIBS) $(HEADERS)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f $(PROGS)
