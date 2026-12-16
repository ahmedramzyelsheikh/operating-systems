# 32 · Linking and loading: a mini readelf, shared vs static, dlopen, dl_iterate_phdr, LD_PRELOAD interposition
PROGS := minireadelf whoami
TESTS := test_elf
LDLIBS := -ldl
include ../../../mk/lab.mk
all: $(BIN)/libgreet.so $(BIN)/libfakepid.so $(BIN)/hello_static $(BIN)/hello_dynamic
$(BIN)/minireadelf $(BIN)/test_elf: elf.h
$(BIN)/libgreet.so: greet.c | $(BIN)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $<
$(BIN)/libfakepid.so: fakepid.c | $(BIN)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $< -ldl
$(BIN)/hello_static: hello.c | $(BIN)
	$(CC) $(CFLAGS) -static -o $@ $<
$(BIN)/hello_dynamic: hello.c | $(BIN)
	$(CC) $(CFLAGS) -o $@ $<
