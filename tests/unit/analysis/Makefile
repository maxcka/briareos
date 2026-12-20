CC = gcc
CFLAGS = -Wall -Wextra -g3 -I../../../include
LDFLAGS = -L../../../lib -lanalysis -lloader -la64 -lbase
LIBS = ../../../lib/libanalysis.a ../../../lib/libloader.a ../../../lib/liba64.a ../../../lib/libbase.a
HEADERS = $(wildcard ../../../include/analysis/*.h ../../../include/a64/*.h \
	../../../include/a64/generated/*.h ../../../include/base/*.h ../../../include/loader/*.h)

.PHONY: all clean

all: test_cfg

test_cfg: test_cfg.c $(HEADERS) $(LIBS)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f test_cfg
