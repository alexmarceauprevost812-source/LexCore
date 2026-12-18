# LexCore - construction (a lancer dans Linux / WSL)
CC      := gcc
LD      := ld
CFLAGS  := -m32 -std=gnu11 -ffreestanding -fno-pie -fno-stack-protector \
           -fno-asynchronous-unwind-tables -nostdlib -O2 -Wall -Wextra
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib

SRC_C := $(wildcard src/*.c)
SRC_S := $(wildcard src/*.S)
OBJ   := $(patsubst src/%,build/%.o,$(SRC_C) $(SRC_S))

NOYAU := build/lexcore.bin

all: $(NOYAU)

build/%.c.o: src/%.c $(wildcard src/*.h)
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

build/%.S.o: src/%.S
	@mkdir -p build
	$(CC) -m32 -c $< -o $@

$(NOYAU): $(OBJ) linker.ld
	$(LD) $(LDFLAGS) $(OBJ) -o $@
	@echo "==> $@ construit"

# Lance LexCore dans une fenetre QEMU
run: $(NOYAU)
	qemu-system-i386 -m 256 -kernel $(NOYAU) -serial stdio

# Test sans ecran : demarre 4 s et affiche la sortie du port serie
test: $(NOYAU)
	timeout 4 qemu-system-i386 -m 256 -kernel $(NOYAU) -display none -serial stdio || true

clean:
	rm -rf build

.PHONY: all run test clean
