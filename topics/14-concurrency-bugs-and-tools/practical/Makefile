# 14 · Concurrency bugs and tools: four classic bugs, each caught by ThreadSanitizer, and each fix verified clean
BUGS := race_counter atomicity order_violation lock_order
TSAN := -fsanitize=thread -g -O1
include ../../../mk/lab.mk
all: $(foreach b,$(BUGS),$(BIN)/$(b)_bug $(BIN)/$(b)_ok)
$(BIN)/%_bug: %.c | $(BIN)
	$(CC) $(CFLAGS) $(TSAN) -o $@ $< $(LDLIBS)
$(BIN)/%_ok: %.c | $(BIN)
	$(CC) $(CFLAGS) $(TSAN) -DFIXED -o $@ $< $(LDLIBS)
