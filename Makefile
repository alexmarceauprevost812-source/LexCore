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

# BusyBox : le vrai paquet Debian i386 (statique, glibc), verifie par son empreinte.
# Plus de 300 outils Linux dans un seul programme : sh, ls, grep, sed, awk, vi...
BUSYBOX_DEB := busybox-static_1.37.0-6+b10_i386.deb
BUSYBOX_SHA := f1952785ffb38752279e11fb0de26f44cdc27586234cca330c256f518042c3c8
BUSYBOX     := externe/busybox

$(BUSYBOX):
	@mkdir -p externe
	curl -sfL -o externe/$(BUSYBOX_DEB) https://deb.debian.org/debian/pool/main/b/busybox/$(BUSYBOX_DEB)
	echo "$(BUSYBOX_SHA)  externe/$(BUSYBOX_DEB)" | sha256sum -c --quiet
	dpkg-deb --fsys-tarfile externe/$(BUSYBOX_DEB) | tar -xO ./usr/bin/busybox > $@
	chmod +x $@

$(DISQUE): $(shell find racine -type f) $(PROGS) $(LINUX) $(BUSYBOX)
	@mkdir -p build
	rm -rf build/racine && cp -r racine build/racine
	mkdir -p build/racine/bin && cp $(PROGS) $(LINUX) build/racine/bin/
	cp $(BUSYBOX) build/racine/bin/busybox
	for outil in $$($(BUSYBOX) --list); do \
	  [ -e build/racine/bin/$$outil ] || ln build/racine/bin/busybox build/racine/bin/$$outil; done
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
	sh outils/clavier-serie.sh 16 \
	   "sleep 30" "^C" \
	   "clavier" "clavier fr" "clavier ca" \
	   "sh -i" "echo Ça marche : é è à ç ô ï É" "echo cafx\\0177é" \
	   "echo «Québec» | wc -c" "echo Bonjour de BusyBox sur \$$(uname -s)" \
	   "cat /lexos/portail.txt | grep -i windows | tr a-z A-Z" "seq 1 1000 | grep 7 | wc -l" PAUSE=3 \
	   "sleep 30" PAUSE=1 "^C" "echo code=\$$?" \
	   "seq 1 99999999 | wc -l" PAUSE=1 "^C" "echo le shell est toujours la" \
	   "cd /essais && ls -l && cat /etc/hostname" \
	   "vi vi.txt" PAUSE=1 "iBonjour depuis vi sur LexCore" "\033" ":wq" PAUSE=1 "cat vi.txt && rm vi.txt" \
	   "ls /bin | wc -l" "exit" "taches" "mem" | \
	   timeout 90 $(QEMU) -display none -serial stdio || true
	@echo "==> Verification du disque par e2fsck (l'outil officiel de Linux)"
	e2fsck -fn $(DISQUE)

clean:
	rm -rf build

.PHONY: all run test clean
