# 30 · Writing device drivers: a misc character device with a blocking ring buffer, poll and ioctl
PROGS := test_ringbuf
EXTRA_CLEAN := *.ko *.o *.mod *.mod.c *.mod.o .*.cmd Module.symvers modules.order
include ../../../mk/lab.mk
$(BIN)/test_ringbuf: ringbuf_lab.h

KDIR ?= /lib/modules/$(shell uname -r)/build
.PHONY: module
module:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules
