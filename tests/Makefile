# Makefile for all test programs

SUBDIRS = 	unit/base \
			unit/loader \
			unit/a64 \
			unit/analysis \
			unit/cli \
			gen

.PHONY: all production $(SUBDIRS) clean

all: $(SUBDIRS)

unit/base unit/loader unit/a64 unit/analysis unit/cli: production

production:
	$(MAKE) -C ../src

$(SUBDIRS):
	$(MAKE) -C $@

clean:
	for dir in $(SUBDIRS); do \
		$(MAKE) -C $$dir clean; \
	done
