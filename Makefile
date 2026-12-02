# Native Linux development build (Windows releases use release.ps1).
CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra

build/linux/flr2csv: src/flr2csv.c include/flr2csv_version.h
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Iinclude $< $(LDFLAGS) $(LDLIBS) -o $@

.PHONY: check clean
check: build/linux/flr2csv
	$< tests/fixtures/smoke.flr build/linux/smoke.csv
	cmp tests/fixtures/smoke.expected build/linux/smoke.csv

clean:
	$(RM) build/linux/flr2csv build/linux/smoke.csv
