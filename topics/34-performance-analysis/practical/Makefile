# 34 · Performance analysis: the USE method on /proc, and a sampling profiler built like perf
PROGS := usecheck profile
TESTS := test_use test_prof
LDLIBS := -rdynamic -ldl
include ../../../mk/lab.mk
$(BIN)/usecheck $(BIN)/test_use: use.h
$(BIN)/profile $(BIN)/test_prof: prof.h
