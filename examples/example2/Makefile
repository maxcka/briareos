CC = aarch64-linux-gnu-gcc
CFLAGS = -Wall -Wextra -g3
#LDFLAGS = 
SRC = example2.c
#OBJ = $(SRC:.c=.o)
PROG = example2
PROG_STATIC = example2-static

all: $(PROG) $(PROG_STATIC)

$(PROG): $(SRC)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(PROG_STATIC): $(SRC)
	$(CC) $(CFLAGS) -static -no-pie -o $@ $^ $(LDFLAGS)

clean:
	rm -f $(PROG) $(PROG_STATIC)