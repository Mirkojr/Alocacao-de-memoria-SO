CC      ?= gcc
CFLAGS  ?= -O2 -std=c11 -Wall -Wextra -D_GNU_SOURCE
FONTES  := $(wildcard src/*.c)
OBJETOS := $(FONTES:src/%.c=build/%.o)

simulador: $(OBJETOS)
	$(CC) $(CFLAGS) -o $@ $^

build/%.o: src/%.c $(wildcard src/*.h) | build
	$(CC) $(CFLAGS) -c -o $@ $<

build:
	mkdir -p build

# Benchmark com os valores padrão (1 GB). Para o hugetlb, rode antes:
#   sudo sh scripts/preparar-hugepages.sh
bench: simulador
	./simulador bench

clean:
	rm -rf build simulador

.PHONY: bench clean
