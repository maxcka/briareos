# Copyright 2025-2026 Maximilian Kallas (maxcka)
# SPDX-License-Identifier: Apache-2.0

# Makefile for all src programs

SUBDIRS = loader base a64 analysis cli

.PHONY: all $(SUBDIRS) clean

all: $(SUBDIRS)

# Build the libraries before linking the CLI against them.
cli: loader base a64 analysis

$(SUBDIRS):
	$(MAKE) -C $@

clean:
	for dir in $(SUBDIRS); do \
		$(MAKE) -C $$dir clean; \
	done
