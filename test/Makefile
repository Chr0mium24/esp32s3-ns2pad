CORE = ../components/ns2pad_core
CFLAGS = -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -I$(CORE)/include

test: build/test_core
	./build/test_core

build/test_core: test_core.c $(CORE)/*.c $(CORE)/include/*.h
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ test_core.c $(CORE)/np_dsu.c $(CORE)/np_hori.c $(CORE)/np_procon.c -lm

clean:
	rm -rf build

.PHONY: test clean live

HOST ?= 127.0.0.1
PORT ?= 26760
live: build/dsu_live
	./build/dsu_live $(HOST) $(PORT) 3

build/dsu_live: dsu_live.c $(CORE)/np_dsu.c $(CORE)/include/np_dsu.h
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ dsu_live.c $(CORE)/np_dsu.c -lm
