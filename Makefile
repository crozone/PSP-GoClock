TARGET = goclock
OBJS = main.o

BUILD_PRX = 1
PRX_EXPORTS = exports.exp

USE_KERNEL_LIBC = 1
USE_KERNEL_LIBS = 1

# Use git describe as version (git tag and/or short commit hash)
VERSION := $(shell git describe --tags --always --dirty 2>/dev/null)

CFLAGS = -O2 -G0 -Wall -std=c99
ifneq ($(VERSION),)
CFLAGS += -DVERSION=\"$(VERSION)\"
endif
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS = $(CFLAGS)

LIBS = -lpspsystemctrl_kernel

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak

.PHONY: debug
debug: CFLAGS += -DDEBUG
debug: clean all
