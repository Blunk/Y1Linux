# make CC=arm-linux-gcc DRM_INCLUDE=<sysroot>/usr/include/libdrm
CFLAGS ?= -Os
DRM_INCLUDE ?= /usr/include/libdrm
FLAGS = -std=gnu11 -Wall -Wextra -Werror -I$(DRM_INCLUDE)

.PHONY: all hello launcher clean
all: hello launcher
hello launcher:
	$(CC) $(CFLAGS) $(FLAGS) $@/$@.c c/y2program.c $(LDFLAGS) -ldrm -o $@/$@
clean:
	rm -f hello/hello launcher/launcher
