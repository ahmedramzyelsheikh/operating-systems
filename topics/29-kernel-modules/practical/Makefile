# 29 · Kernel architecture and modules: a loadable module with parameters and a /proc file (built with kbuild by test.sh)
EXTRA_CLEAN := *.ko *.o *.mod *.mod.c *.mod.o .*.cmd Module.symvers modules.order .tmp_versions
include ../../../mk/lab.mk

KDIR ?= /lib/modules/$(shell uname -r)/build
.PHONY: module
module:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules
