# Copyright 2025-2026 Maximilian Kallas (maxcka)
# SPDX-License-Identifier: Apache-2.0

# top-level Makefile. build everything in all subdirs

SUBDIRS = src tests examples

.PHONY: all $(SUBDIRS) clean generate-a64 check-generated-a64 survey-instructions check-instruction-coverage check-loader-sanitizers

all: $(SUBDIRS)

# Generation is explicit. Ordinary builds compile committed C without Python.
generate-a64:
	python3 -B tools/a64/gen_decoder.py

check-generated-a64:
	python3 -B tools/a64/gen_decoder.py --check

# Rebuild fixtures, then instrument loader unit/failure tests in temporary output.
check-loader-sanitizers:
	$(MAKE) -C tests/gen
	./tests/run_loader_sanitizers.sh

# Opt-in compiler coverage experiment; ordinary builds remain unchanged.
survey-instructions: src
	python3 -B tools/a64/survey_instructions.py

# Enforce every application word at default and integer O0–O3 with reviewed tools.
check-instruction-coverage: src
	python3 -B tools/a64/survey_instructions.py --require-coverage
	./tests/integration/test_instruction_coverage.sh examples/instruction_survey/build/inventory.json

# Build production libraries before linking tests against them.
tests: src

#$(SUBDIRS):
#	$(MAKE) -C $@

src:
	$(MAKE) -C $@

tests:
	$(MAKE) -C $@

examples:
	$(MAKE) -C $@


clean:
	for dir in $(SUBDIRS); do \
		$(MAKE) -C $$dir clean; \
	done
	rm -rf examples/instruction_survey/build
