# 37 · OS security: seccomp-bpf, Landlock, capabilities, NX, ASLR, and stack canaries vs a buffer overflow
PROGS := sandbox smash_canary smash_nocanary
TESTS := test_security
EXTRA_CLEAN :=
include ../../../mk/lab.mk
$(BIN)/sandbox $(BIN)/test_security: sandbox.h
# the same vulnerable program, with and without a stack canary (fortify off, so the canary is what catches it)
$(BIN)/smash_canary: smash.c | $(BIN)
	$(CC) $(CFLAGS) -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fstack-protector-all -o $@ smash.c
$(BIN)/smash_nocanary: smash.c | $(BIN)
	$(CC) $(CFLAGS) -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector -o $@ smash.c
