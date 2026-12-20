DATA_VALID = ../data/valid
DATA_INVALID = ../data/invalid
SCRIPTS = ./scripts

CC = aarch64-linux-gnu-gcc
CFLAGS = -Wall -Wextra -g3
#LDFLAGS = 
SRC = sample1.c
#OBJ = $(SRC:.c=.o)
PROG = 	$(DATA_VALID)/sample1.elf \
		$(DATA_VALID)/decode_sample.elf \
		$(DATA_VALID)/disassemble_sample.elf \
		$(DATA_VALID)/disassemble_stripped.elf \
		$(DATA_VALID)/cfg_sample.elf \
		$(DATA_VALID)/cfg_stripped.elf \
		$(DATA_VALID)/raw_sample.elf \
		$(DATA_VALID)/raw_sample.bin \
		$(DATA_VALID)/dynamic_provider.so \
		$(DATA_VALID)/dynamic_pie.elf \
		$(DATA_VALID)/dynamic_shared.elf \
		$(DATA_VALID)/dynamic_gnu_imports.elf \
		$(DATA_INVALID)/bad_magic.elf


.PHONY: all symbols disassemble reads loader dynamic clean

all: $(PROG) symbols disassemble reads loader dynamic

symbols: $(SCRIPTS)/make_symbol_fixtures.py
	python3 -B $<

disassemble: $(SCRIPTS)/make_disassemble_fixtures.py $(SCRIPTS)/make_symbol_fixtures.py
	python3 -B $(SCRIPTS)/make_disassemble_fixtures.py

reads: $(SCRIPTS)/make_read_fixtures.py $(SCRIPTS)/make_symbol_fixtures.py
	python3 -B $(SCRIPTS)/make_read_fixtures.py

loader: $(SCRIPTS)/make_loader_fixtures.py $(SCRIPTS)/make_symbol_fixtures.py
	python3 -B $(SCRIPTS)/make_loader_fixtures.py

dynamic: $(SCRIPTS)/make_dynamic_fixtures.py $(DATA_VALID)/dynamic_pie.elf \
		$(DATA_VALID)/dynamic_shared.elf $(DATA_VALID)/dynamic_gnu_imports.elf | $(DATA_INVALID)
	python3 -B $<

$(DATA_VALID)/sample1.elf: $(SRC)
	$(CC) $(CFLAGS) -o $@ $^

$(DATA_VALID)/decode_sample.elf: decode_sample.S
	$(CC) -nostdlib -static -no-pie -Wl,-Ttext=0x10000 \
		-Wl,-e,_start -o $@ $<

$(DATA_VALID)/disassemble_sample.elf: disassemble_sample.S
	$(CC) -nostdlib -static -no-pie -Wl,-Ttext=0x10000 \
		-Wl,-e,main -o $@ $<

$(DATA_VALID)/disassemble_stripped.elf: $(DATA_VALID)/disassemble_sample.elf
	aarch64-linux-gnu-strip --strip-all -o $@ $<

$(DATA_VALID)/cfg_sample.elf: cfg_sample.S
	$(CC) -nostdlib -static -no-pie -Wl,-Ttext=0x1000 \
		-Wl,-e,main -o $@ $<

$(DATA_VALID)/cfg_stripped.elf: $(DATA_VALID)/cfg_sample.elf
	aarch64-linux-gnu-strip --strip-all -o $@ $<

$(DATA_VALID)/raw_sample.elf: raw_sample.S
	$(CC) -nostdlib -static -no-pie -Wl,-Ttext=0x1000 \
		-Wl,-e,_start -o $@ $<

$(DATA_VALID)/raw_sample.bin: $(DATA_VALID)/raw_sample.elf
	aarch64-linux-gnu-objcopy -O binary -j .text $< $@

$(DATA_VALID)/dynamic_provider.so: dynamic_provider.S
	$(CC) -nostdlib -shared -o $@ $<

$(DATA_VALID)/dynamic_pie.elf: dynamic_client.S $(DATA_VALID)/dynamic_provider.so
	$(CC) -nostdlib -pie -Wl,-e,client_entry,--export-dynamic,--hash-style=sysv -o $@ $^

$(DATA_VALID)/dynamic_shared.elf: dynamic_client.S $(DATA_VALID)/dynamic_provider.so
	$(CC) -nostdlib -shared -Wl,--hash-style=gnu -o $@ $^

$(DATA_VALID)/dynamic_gnu_imports.elf: dynamic_client.S $(DATA_VALID)/dynamic_provider.so
	$(CC) -nostdlib -pie -Wl,-e,client_entry,--hash-style=gnu -o $@ $^

$(DATA_INVALID)/bad_magic.elf: $(DATA_VALID)/sample1.elf $(SCRIPTS)/make_bad_magic.sh
	# take first prereq and target as args
	$(SCRIPTS)/make_bad_magic.sh $< $@

# Create output directories before any compiler/shell fixture recipe, including
# direct and parallel builds. Order-only prerequisites keep directory timestamp
# changes out of rebuild decisions and out of automatic source lists such as $^.
$(PROG): | $(DATA_VALID) $(DATA_INVALID)

$(DATA_VALID) $(DATA_INVALID):
	mkdir -p $@


clean:
	rm -f $(PROG)
	rm -f $(DATA_VALID)/symbols_*.elf $(DATA_INVALID)/symbols_*.elf
	rm -f $(DATA_VALID)/disassemble_*.elf
	rm -f $(DATA_VALID)/reads_*.elf $(DATA_INVALID)/reads_*.elf
	rm -f $(DATA_VALID)/loader_*.elf $(DATA_INVALID)/loader_*.elf
	rm -f $(DATA_VALID)/dynamic_*.elf $(DATA_INVALID)/dynamic_*.elf
