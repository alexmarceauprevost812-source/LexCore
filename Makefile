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

# Programmes (anneau 3) : ELF i386 statiques, appels systeme Linux
PROG_SRC := $(wildcard programmes/*.c)
PROGS    := $(patsubst programmes/%.c,build/bin/%,$(PROG_SRC))
PFLAGS   := -m32 -std=gnu11 -ffreestanding -fno-pie -fno-stack-protector \
            -fno-asynchronous-unwind-tables -nostdlib -O2 -Wall -Wextra

build/bin/%: programmes/%.c programmes/lexlib.h programmes/programme.ld
	@mkdir -p build/bin
	$(CC) $(PFLAGS) -c $< -o $@.o
	$(LD) -m elf_i386 -T programmes/programme.ld $@.o -o $@
	@rm -f $@.o

# Disque de 16 Mo : systeme de fichiers ext2 sur les 14 premiers Mo, la fin
# reste libre pour les essais d'ecriture brute du pilote.
# Programmes Linux ordinaires : gcc + glibc, rien de propre a LexCore
LINUX_SRC := $(wildcard linux/*.c)
LINUX     := $(patsubst linux/%.c,build/linux/%,$(LINUX_SRC))

build/linux/%: linux/%.c
	@mkdir -p build/linux
	$(CC) -m32 -static -O2 $< -o $@
	strip $@

$(DISQUE): $(shell find racine -type f) $(PROGS) $(LINUX)
	@mkdir -p build
	rm -rf build/racine && cp -r racine build/racine
	mkdir -p build/racine/bin && cp $(PROGS) $(LINUX) build/racine/bin/
	mkdir -p build/racine/essais && seq 1 10000 > build/racine/essais/grand.txt
	dd if=/dev/zero of=$@ bs=1M count=16 status=none
	mke2fs -q -F -t ext2 -b 1024 -d build/racine $@ 14336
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
	(sleep 12; for c in "ls /essais" "cat /essais/souvenir.txt" lsh "args a b c" crash exit disque mem; \
	   do printf '%s\r' "$$c"; sleep 1.5; done; sleep 1) | \
	   timeout 30 $(QEMU) -display none -serial stdio || true
	@echo "==> Verification du disque par e2fsck (l'outil officiel de Linux)"
	e2fsck -fn $(DISQUE)

clean:
	rm -rf build

.PHONY: all run test clean
