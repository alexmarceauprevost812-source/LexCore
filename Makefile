# LexCore - construction (a lancer dans Linux / WSL)
CC      := gcc
LD      := ld
CFLAGS  := -m32 -std=gnu11 -ffreestanding -fno-pie -fno-stack-protector \
           -fno-asynchronous-unwind-tables -nostdlib -O2 -Wall -Wextra
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib

SRC_C := $(wildcard src/*.c)
SRC_S := $(wildcard src/*.S)
OBJ   := $(patsubst src/%,build/%.o,$(SRC_C) $(SRC_S))

NOYAU  := build/lexcore.bin
DISQUE := build/disque.img
QEMU   := qemu-system-i386 -m 256 -kernel $(NOYAU) \
          -drive file=$(DISQUE),format=raw,if=ide,index=0

all: $(NOYAU) $(DISQUE)

# Disque de 8 Mo : systeme de fichiers ext2 sur les 7 premiers Mo, le dernier Mo
# reste libre pour les essais d'ecriture brute du pilote.
$(DISQUE): $(shell find racine -type f)
	@mkdir -p build
	rm -rf build/racine && cp -r racine build/racine
	mkdir -p build/racine/essais && seq 1 10000 > build/racine/essais/grand.txt
	dd if=/dev/zero of=$@ bs=1M count=8 status=none
	mke2fs -q -F -t ext2 -b 1024 -d build/racine $@ 7168
	@echo "==> $@ construit"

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
run: all
	$(QEMU) -serial stdio

# Test sans ecran : demarre, tape quelques commandes par le port serie, affiche tout
test: all
	(sleep 4; for c in aide ls "ls /lexos" "cat bienvenue.txt" "cat /lexos/portail.txt" taches mem; \
	   do printf '%s\r' "$$c"; sleep 0.4; done; sleep 1) | \
	   timeout 10 $(QEMU) -display none -serial stdio || true

clean:
	rm -rf build

.PHONY: all run test clean
