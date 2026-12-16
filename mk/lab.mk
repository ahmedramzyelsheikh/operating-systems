# lab.mk — shared build rules for every practical.
#
# A practical's Makefile sets PROGS (programs to build) and TESTS (test programs to build and run), includes this
# file, then adds extra prerequisites, e.g.  $(BIN)/test_alloc: alloc.c alloc.h
# `make test` builds everything and runs each test, then test.sh if there is one.

ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
CC ?= gcc
CFLAGS += -std=gnu17 -O2 -g -Wall -Wextra -Werror -pthread -I$(ROOT)/lib
LDLIBS += -pthread
BIN := bin

.PHONY: all test clean
all: $(addprefix $(BIN)/,$(PROGS) $(TESTS))

$(BIN):
	@mkdir -p $@

$(BIN)/%: %.c | $(BIN)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) $(LDLIBS)

test: all
	@set -e; for t in $(TESTS); do echo "== $$t"; ./$(BIN)/$$t; done; \
	if [ -f test.sh ]; then echo "== test.sh"; bash ./test.sh; fi

clean:
	rm -rf $(BIN) $(EXTRA_CLEAN)
