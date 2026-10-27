CC = aarch64-linux-gnu-gcc
# Keep the processing stages visible and large enough to inspect across chunks.
CFLAGS = -Wall -Wextra -g3 -O0
SRC = example3.c
PROG = example3
PROG_STATIC = example3-static

.PHONY: all clean

all: $(PROG) $(PROG_STATIC)

$(PROG): $(SRC)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(PROG_STATIC): $(SRC)
	$(CC) $(CFLAGS) -static -no-pie -o $@ $^ $(LDFLAGS)

clean:
	rm -f $(PROG) $(PROG_STATIC)
