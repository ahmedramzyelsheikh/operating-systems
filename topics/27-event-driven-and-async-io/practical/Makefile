# 27 · Event-driven and asynchronous I/O: a one-thread epoll echo server, and io_uring with raw system calls
PROGS := echoserver
TESTS := test_async
include ../../../mk/lab.mk
$(BIN)/echoserver $(BIN)/test_async: echo.h uring.h
