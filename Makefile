# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - construction (a lancer dans Linux / WSL)
CC      := gcc
LD      := ld
CFLAGS  := -m32 -std=gnu11 -ffreestanding -fno-pie -fno-stack-protector \
           -fno-asynchronous-unwind-tables -nostdlib -O2 -Wall -Wextra
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib

SRC_C := $(wildcard src/*.c)
SRC_S := $(wildcard src/*.S)
OBJ   := $(patsubst src/%,build/%.o,$(SRC_C) $(SRC_S)) build/police.o

NOYAU  := build/lexcore.bin
DISQUE := build/disque.img
# Copie de travail du contenu du disque. Sous WSL, on la met dans le systeme de fichiers
# Linux : l'antivirus de Windows retire parfois des .exe de Wine (taskmgr.exe) copies sur C:.
RACINE ?= $(if $(WSL_DISTRO_NAME),$(HOME)/.cache/lexcore/racine,build/racine)
# Le disque est branche sur une carte AHCI (SATA, DMA), comme sur un PC moderne.
# QEMU_IDE : l'ancien branchement (IDE), pour verifier le pilote PIO de secours.
DISQUE_AHCI := -drive file=$(DISQUE),format=raw,if=none,id=disque \
               -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0
QEMU     := qemu-system-i386 -m 256 -kernel $(NOYAU) $(DISQUE_AHCI)
QEMU_IDE := qemu-system-i386 -m 256 -kernel $(NOYAU) -drive file=$(DISQUE),format=raw,if=ide,index=0
# Demarrage par GRUB (un CD), comme un vrai PC : GRUB prepare l'ecran graphique
# (VBE ; GOP sur un PC UEFI) et le donne au noyau. QEMU -kernel n'en donne pas :
# LexCore y reste en mode texte (le repli, essaye par test-texte, test-pio...).
ISO        := build/lexcore.iso
QEMU_GRUB  := qemu-system-i386 -m 256 -cdrom $(ISO) -boot d $(DISQUE_AHCI)
# Les ports des essais (15454...) : hors de la plage que Linux prete au hasard aux connexions
# (32768 a 60999). Un port emprunte juste avant empeche QEMU de demarrer.
MONITEUR   ?= 15454

all: $(NOYAU) $(DISQUE) $(ISO)

$(ISO): $(NOYAU) outils/iso.sh
	sh outils/iso.sh $(NOYAU) $@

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

# Disque de 256 Mo : systeme de fichiers ext2 sur les 254 premiers Mo, la fin
# reste libre pour les essais d'ecriture brute du pilote.
# Programmes Linux ordinaires : gcc + glibc, rien de propre a LexCore
LINUX_SRC := $(wildcard linux/*.c)
LINUX     := $(patsubst linux/%.c,build/linux/%,$(LINUX_SRC))

build/linux/%: linux/%.c
	@mkdir -p build/linux
	$(CC) -m32 -static -O2 $< -o $@
	strip $@

# Le bureau de LexOS (bureau/) : le fond, l'ecran d'accueil, les fenetres, la barre, le dock et le logo anime, en C
# avec libX11, Xext (la forme des favoris) et Xft (polices lisses). Leurs bibliotheques sont deja sur le disque avec
# Xorg ; pour les construire, il faut les en-tetes 32 bits : libxft-dev:i386 et libxext-dev:i386.
BUREAU_SRC := $(wildcard bureau/*.c)
BUREAU     := $(patsubst bureau/%.c,build/bureau/lexos-%,$(BUREAU_SRC))

build/bureau/lexos-%: bureau/%.c $(wildcard bureau/*.h)
	@mkdir -p build/bureau
	$(CC) -m32 -O2 -Wall -Wextra -I/usr/include/freetype2 $< -o $@ -lXft -lXext -lfontconfig -lX11 -lm
	strip $@

# Programmes Linux dynamiques (sans -static) : la glibc partagee de Debian
# (libc6-i386 ou libc6:i386, celle que prend gcc -m32) est copiee sur le disque,
# avec l'interpreteur ld-linux.so.2 qui la charge au demarrage.
build/linux/dynamique: linux/dynamique.c
	@mkdir -p build/linux
	$(CC) -m32 -O2 $< -o $@ -lm
	strip $@

LIBS_I386 := ld-linux.so.2 libc.so.6 libm.so.6 libgcc_s.so.1

# Wine minimal (32 bits, sans X11), compile a part depuis les sources officielles
# signees de WineHQ (licence LGPL) : voir wine/LISEZMOI.md. S'il n'est pas la, le
# disque est construit sans lui.
WINE_INSTALLE ?= $(HOME)/wine-lexcore/installe/opt/wine
WINE_SOURCES  ?= $(HOME)/wine-lexcore/wine-10.0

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

# Le serveur X : les vrais paquets Debian trixie i386 (Xorg, fbdev, evdev, xterm,
# polices...), liste fixee dans xorg/paquets.txt par outils/xorg-paquets.py (index
# signe par Debian). Chaque paquet est retelecharge chez snapshot.debian.org, a la
# meme date, et verifie par son empreinte SHA-256 et sa taille. glibc reste celle
# de /lib32 ; les autres bibliotheques vont dans /usr/lib/i386-linux-gnu, que le lien
# /usr/lib32 rend visible au ld.so de LexCore.
XORG_LISTE  := xorg/paquets.txt
XORG_RACINE := externe/xorg-racine
XORG_FAIT   := $(XORG_RACINE)/.fait
XORG_DATE   := $(shell sed -n 's/.*snapshot \([0-9TZ]*\).*/\1/p' $(XORG_LISTE))

$(XORG_FAIT): $(XORG_LISTE)
	@mkdir -p externe/xorg-debs
	rm -rf $(XORG_RACINE) && mkdir -p $(XORG_RACINE)
	grep -v '^#' $(XORG_LISTE) | while read archive chemin sha taille; do \
	  deb=externe/xorg-debs/$${chemin##*/}; \
	  [ -f $$deb ] && echo "$$sha  $$deb" | sha256sum -c --quiet 2>/dev/null || \
	    curl -sfL --retry 3 -o $$deb https://snapshot.debian.org/archive/$$archive/$(XORG_DATE)/$$chemin; \
	  [ "$$(stat -c %s $$deb)" = "$$taille" ] && echo "$$sha  $$deb" | sha256sum -c --quiet || \
	    { echo "ECHEC : $$deb (empreinte ou taille)"; exit 1; }; \
	  dpkg-deb -x $$deb $(XORG_RACINE) || exit 1; \
	done
	ln -sfn lib/i386-linux-gnu $(XORG_RACINE)/usr/lib32
	sh xorg/preparer.sh $(XORG_RACINE)
	touch $@

# Monde Windows : de vrais .exe (PE 32 bits) compiles par mingw-w64.
# On prend le mingw du systeme s'il est installe, sinon les paquets officiels
# Debian (verifies par leur empreinte) sont extraits dans externe/, sans sudo.
MINGW_PAQUETS := \
  b/binutils-mingw-w64/binutils-mingw-w64-i686_2.44-3+12+b1_amd64.deb:a8b90b43c53371e436e804a2335bfef77824dbd3d40c74e01acbed04ad333310 \
  g/gcc-mingw-w64/gcc-mingw-w64-i686-win32_14.2.0-19+27+b1_amd64.deb:918cc18b87ccaa197a2abf53d00382cb48779a99ea5c9c10413099d92a4dfa1f \
  g/gcc-mingw-w64/gcc-mingw-w64-base_14.2.0-19+27+b1_amd64.deb:8d2c64b886ab4a435a78ddc4cd3b510f149b65fbd6be8472e8f460627562718a \
  m/mingw-w64/mingw-w64-i686-dev_12.0.0-5_all.deb:ddd5f65c29014ae67b89df146a8016f38056a9d8eadbccd17cae4c00ccd01528 \
  m/mingw-w64/mingw-w64-common_12.0.0-5_all.deb:97dce5d0d8aff1cade4786ad4ef5078345477a598829afcac2e7f2fbc5399990
MINGW_EXTRAIT := externe/mingw/usr/bin/i686-w64-mingw32-gcc-win32
MINGW_CC      := $(or $(shell command -v i686-w64-mingw32-gcc 2>/dev/null),$(MINGW_EXTRAIT))
WINDOWS_SRC   := $(wildcard windows/*.c)
WINDOWS       := $(patsubst windows/%.c,build/windows/%.exe,$(WINDOWS_SRC))

$(MINGW_EXTRAIT):
	@mkdir -p externe/mingw-debs externe/mingw
	for p in $(MINGW_PAQUETS); do \
	  chemin=$${p%%:*}; sha=$${p##*:}; deb=externe/mingw-debs/$${chemin##*/}; \
	  [ -f $$deb ] || curl -sfL -o $$deb https://deb.debian.org/debian/pool/main/$$chemin; \
	  echo "$$sha  $$deb" | sha256sum -c --quiet && dpkg-deb -x $$deb externe/mingw || exit 1; \
	done

build/windows/%.exe: windows/%.c $(if $(findstring externe/,$(MINGW_CC)),$(MINGW_EXTRAIT))
	@mkdir -p build/windows
	$(MINGW_CC) -O2 -Wall -Wextra -nostdlib -ffreestanding -e _debut -s $< -o $@ -lkernel32

$(DISQUE): $(shell find racine -type f) $(PROGS) $(LINUX) $(BUSYBOX) $(WINDOWS) $(XORG_FAIT) $(BUREAU) bureau/lexos-bureau.sh bureau/lexos-demarrer.sh bureau/materiel.sh bureau/terminal.sh bureau/pro-shell.sh $(wildcard bureau/*.conf) bureau/fonds/lexos-pro.png outils/fond-image.py bureau/a-propos.txt $(wildcard polices/*) outils/icones.py $(wildcard bureau/icones/*.pam) xorg/XTerm xorg/xorg.conf xorg/twmrc Makefile $(wildcard $(WINE_INSTALLE)/bin/wineserver)
	@mkdir -p build
	rm -rf $(RACINE) && mkdir -p $(dir $(RACINE)) && cp -r racine $(RACINE)
	mkdir -p $(RACINE)/bin && cp $(PROGS) $(LINUX) $(RACINE)/bin/
	cp $(BUSYBOX) $(RACINE)/bin/busybox
	cp -a $(XORG_RACINE)/etc $(XORG_RACINE)/usr $(XORG_RACINE)/var $(RACINE)/ && rm -f $(RACINE)/.fait && cp xorg/xorg.conf $(RACINE)/etc/X11/xorg.conf && mkdir -p $(RACINE)/etc/X11/twm && cp xorg/twmrc $(RACINE)/etc/X11/twm/system.twmrc
	cat xorg/XTerm >> $(RACINE)/etc/X11/app-defaults/XTerm
	cp $(BUREAU) $(RACINE)/usr/bin/
	install -m 755 bureau/lexos-bureau.sh $(RACINE)/usr/bin/lexos-bureau
	install -m 755 bureau/lexos-demarrer.sh $(RACINE)/usr/bin/lexos-demarrer
	install -m 755 bureau/materiel.sh $(RACINE)/usr/bin/materiel
	install -m 755 bureau/terminal.sh $(RACINE)/usr/bin/lexos-terminal
	mkdir -p $(RACINE)/etc/lexos && cp bureau/*.conf bureau/a-propos.txt $(RACINE)/etc/lexos/ && cp bureau/pro-shell.sh $(RACINE)/etc/lexos/pro-shell
	mkdir -p $(RACINE)/usr/share/fonts/truetype/lexos && cp polices/*.ttf polices/LICENCE-Audiowide.txt polices/LICENCE-JetBrainsMono.txt $(RACINE)/usr/share/fonts/truetype/lexos/
	mkdir -p $(RACINE)/usr/share/lexos/fonds && python3 outils/fond-image.py bureau/fonds/lexos-pro.png $(RACINE)/usr/share/lexos/fonds/wine.ppm
	python3 outils/icones.py $(RACINE)/usr/share/lexos/icones && cp bureau/icones/*.pam $(RACINE)/usr/share/lexos/icones/
	cp $(WINDOWS) $(RACINE)/bin/
	mkdir -p $(RACINE)/lib $(RACINE)/lib32
	for l in $(LIBS_I386); do cp -L $$($(CC) -m32 -print-file-name=$$l) $(RACINE)/lib32/$$l; done
	cp $(RACINE)/lib32/ld-linux.so.2 $(RACINE)/lib/ld-linux.so.2
	# le chargeur de libc6-i386 cherche dans /lib32, celui de libc6:i386 dans /lib/i386-linux-gnu :
	# gcc -m32 prend l'un ou l'autre selon les paquets de l'hote ; les deux trouvent la meme glibc
	rm -rf $(RACINE)/lib/i386-linux-gnu && ln -s ../lib32 $(RACINE)/lib/i386-linux-gnu
	for outil in $$($(BUSYBOX) --list); do \
	  [ -e $(RACINE)/bin/$$outil ] || ln $(RACINE)/bin/busybox $(RACINE)/bin/$$outil; done
	mkdir -p $(RACINE)/essais && seq 1 10000 > $(RACINE)/essais/grand.txt
	# l'ecran donne par le chargeur, comme efifb sous Linux : fbdevhw de Xorg lit
	# /sys/class/graphics/fb0/device/subsystem et refuse un /dev/fb0 qui n'a pas ce
	# lien (ou dont le lien mene a bus/pci : une vraie carte, qu'il laisse a d'autres)
	mkdir -p $(RACINE)/sys/class/graphics $(RACINE)/sys/devices/platform/efi-framebuffer.0/graphics/fb0 $(RACINE)/sys/bus/platform
	ln -sfn ../../devices/platform/efi-framebuffer.0/graphics/fb0 $(RACINE)/sys/class/graphics/fb0
	ln -sfn ../../../efi-framebuffer.0 $(RACINE)/sys/devices/platform/efi-framebuffer.0/graphics/fb0/device
	ln -sfn ../../../bus/platform $(RACINE)/sys/devices/platform/efi-framebuffer.0/subsystem
	mkdir -p $(RACINE)/tmp $(RACINE)/dev/shm $(RACINE)/tmp/.X11-unix && chmod 1777 $(RACINE)/tmp $(RACINE)/dev/shm $(RACINE)/tmp/.X11-unix
	touch $(RACINE)/dev/null $(RACINE)/dev/zero $(RACINE)/dev/random $(RACINE)/dev/urandom
	if [ -d "$(WINE_INSTALLE)" ]; then mkdir -p $(RACINE)/opt && cp -a "$(WINE_INSTALLE)" $(RACINE)/opt/wine && \
	  mkdir -p $(RACINE)/opt/wine/share/doc/wine && \
	  cp $(WINE_SOURCES)/LICENSE $(WINE_SOURCES)/COPYING.LIB $(WINE_SOURCES)/AUTHORS $(RACINE)/opt/wine/share/doc/wine/ && \
	  mkdir -p $(RACINE)/home/wine/.wine && cp racine/etc/wine/user.reg $(RACINE)/home/wine/.wine/; fi
	mkdir -p $(RACINE)/root $(RACINE)/home/wine
	# Les dossiers de tous les jours, que Fichiers montre en haut
	mkdir -p $(RACINE)/root/Documents $(RACINE)/root/Images $(RACINE)/root/Musique $(RACINE)/root/Téléchargements
	# Du cote Wine : le bureau et la corbeille de l'utilisateur wine (outils/disque.sh les lui donne), l'image de
	# la veille, et les installateurs du Magasin : ceux de magasin/, un dossier local que git ne suit pas
	mkdir -p $(RACINE)/home/wine/Bureau $(RACINE)/home/wine/Corbeille $(RACINE)/usr/share/lexos/magasin
	cp bureau/fonds/lexos-pro.png $(RACINE)/usr/share/lexos/veille.png
	if ls magasin/*.exe > /dev/null 2>&1; then cp magasin/*.exe $(RACINE)/usr/share/lexos/magasin/; fi
	# Des modes normaux (sous WSL, ce qui vient de C: est en 777) ; /opt/wine garde les siens
	find $(RACINE) -path $(RACINE)/opt -prune -o -path $(RACINE)/usr -prune -o -type d -exec chmod 755 {} +
	find $(RACINE) -path $(RACINE)/opt -prune -o -path $(RACINE)/usr -prune -o -type f -exec chmod 644 {} +
	chmod 755 $(RACINE)/bin/* $(RACINE)/lib/* $(RACINE)/lib32/*
	chmod 1777 $(RACINE)/tmp $(RACINE)/dev/shm $(RACINE)/tmp/.X11-unix
	chmod 700 $(RACINE)/root
	sh outils/disque.sh $(RACINE) $@
	@echo "==> $@ construit"

build/%.c.o: src/%.c $(wildcard src/*.h)
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

build/%.S.o: src/%.S
	@mkdir -p build
	$(CC) -m32 -c $< -o $@

# La police de la console graphique (Terminus, SIL OFL 1.1 : voir polices/LICENCE-OFL.txt),
# integree telle quelle dans le noyau
build/police.o: polices/Uni2-Terminus16.psf
	@mkdir -p build
	$(LD) -m elf_i386 -r -b binary $< -o $@

$(NOYAU): $(OBJ) linker.ld
	$(LD) $(LDFLAGS) $(OBJ) -o $@
	@echo "==> $@ construit"

# Lance LexCore dans une fenetre QEMU
run: all
	$(QEMU_GRUB) -serial stdio

# Test sans ecran : fabrique des fichiers orphelins (LexCore doit les liberer au
# demarrage), demarre, tape quelques commandes par le port serie, affiche tout.
# Les commandes partent quand LexCore est pret (au plus ATTENTE secondes) ; DUREE
# borne tout l'essai. La CI de GitHub, plus lente, les allonge.
ATTENTE ?= 60
DUREE   ?= 240
test: all
	sh outils/orphelins.sh $(DISQUE)
	: > build/test.txt
	SORTIE=build/test.txt sh outils/clavier-serie.sh $(ATTENTE) \
	   "sleep 30" "^C" \
	   "portail natif" "bonjour.exe un \"deux trois\"" \
	   "clavier" "clavier fr" "clavier ca" \
	   "trace tout" "args un deux" "trace manques" \
	   "sh -i" "bonjour.exe lance par BusyBox && echo code=\$$?" "dynamique | tail -1" "/usr/bin/materiel | grep Processeur" \
	   "export HOME=/tmp WINEPREFIX=/tmp/prefixe" "mkdir -p /tmp/prefixe" PAUSE=1 \
	   "W=/opt/wine/bin; [ -x \$$W/wine ] && \$$W/wine --version" PAUSE=2 \
	   "[ -x \$$W/wineserver ] && \$$W/wineserver -p" PAUSE=3 \
	   "ls /tmp/.wine-0/*/" "\$$W/wineserver -k && echo wineserver arrete" PAUSE=3 \
	   "echo Ça marche : é è à ç ô ï É" "echo cafx\\0177é" \
	   "echo cache > /dev/null && echo rien vu" "head -c 1000 /dev/zero | wc -c" "touch /tmp/reste && ls /tmp" "echo «Québec» | wc -c" "echo Bonjour de BusyBox sur \$$(uname -s)" \
	   "cat /lexos/portail.txt | grep -i windows | tr a-z A-Z" "seq 1 1000 | grep 7 | wc -l" PAUSE=3 \
	   "sleep 30" PAUSE=1 "^C" "echo code=\$$?" \
	   "seq 1 99999999 | wc -l" PAUSE=1 "^C" "echo le shell est toujours la" \
	   "cd /essais && ls -l && cat /etc/hostname" \
	   "vi vi.txt" PAUSE=1 "iBonjour depuis vi sur LexCore" "\033" ":wq" PAUSE=1 "cat vi.txt && rm vi.txt" \
	   "ls /bin | wc -l" "lexterm --colorer \"ls | patate\"" "exit" \
	   "echo Photo : à é è ç ô É À Ç Œ «LexOS»" PHOTO=build/photo-console.ppm \
	   "dessin 6" PAUSE=3 PHOTO=build/photo-dessin.ppm PAUSE=5 \
	   "souris 30" PAUSE=3 QEMU="mouse_move 10 20" QEMU="mouse_move 20 0" QEMU="mouse_button 1" \
	   QEMU="mouse_button 0" QEMU="mouse_move 0 0 1" PAUSE=3 "pty" PAUSE=5 "taches" "mem" | \
	   timeout $(DUREE) $(QEMU_GRUB) -display none -serial stdio -monitor tcp:127.0.0.1:$(MONITEUR),server,nowait \
	   2>&1 | tee build/test.txt || true
	@echo "==> Verification de ce que LexCore a affiche (build/test.txt)"
	@tr -d '\r' < build/test.txt > build/test-net.txt
	@grep -aq "LexCore est pret" build/test-net.txt || { echo "ECHEC : LexCore n'a pas fini de demarrer"; exit 1; }
	@grep -aq "38;2;94;203;255mls.*38;2;255;77;77mpatate" build/test-net.txt || { echo "ECHEC : lexterm ne colore pas (ls en bleu, patate en rouge)"; exit 1; }
	@! grep -aE "\[ECHEC\]|PANIQUE|essai\(s\) en echec" build/test-net.txt || { echo "ECHEC : voir les lignes ci-dessus"; exit 1; }
	@grep -aq "^le shell est toujours la" build/test-net.txt || { echo "ECHEC : les commandes tapees ne sont pas toutes passees"; exit 1; }
	@grep -aq "Ecran graphique .* (donne par le chargeur)" build/test-net.txt || { echo "ECHEC : GRUB n'a pas donne d'ecran graphique"; exit 1; }
	@grep -aq "Souris PS/2 : trouvee, avec roulette" build/test-net.txt || { echo "ECHEC : pas de souris PS/2 avec roulette"; exit 1; }
	@[ $$(grep -ac "^  Processeur : " build/test-net.txt) = 2 ] || { echo "ECHEC : le materiel (au demarrage, puis par la commande materiel)"; exit 1; }
	@grep -aq "^souris : tout est juste" build/test-net.txt || { echo "ECHEC : /bin/souris (les mouvements de QEMU)"; exit 1; }
	@grep -aq "^pty : tout est juste" build/test-net.txt || { echo "ECHEC : /bin/pty (les pseudo-terminaux)"; exit 1; }
	@echo "==> $$(grep -acF '[ OK ]' build/test-net.txt) essais [ OK ], aucun en echec"
	@echo "==> Les photos de l'ecran (QEMU screendump)"
	python3 outils/photo.py polices/Uni2-Terminus16.psf build/photo-console.ppm build/photo-dessin.ppm
	@echo "==> Verification du disque par e2fsck (l'outil officiel de Linux)"
	e2fsck -fn $(DISQUE)
	$(MAKE) --no-print-directory test-pio
	$(MAKE) --no-print-directory test-panne
	$(MAKE) --no-print-directory test-texte
	$(MAKE) --no-print-directory test-arret
	$(MAKE) --no-print-directory test-lent
	$(MAKE) --no-print-directory test-verrou
	$(MAKE) --no-print-directory test-horloge
	$(MAKE) --no-print-directory test-materiel
	$(MAKE) --no-print-directory test-impatient
	$(MAKE) --no-print-directory test-souris
	$(MAKE) --no-print-directory test-iso
	$(MAKE) --no-print-directory test-x

# Jamais d'ecran noir : sans ecran graphique (QEMU -kernel) et avec ecran=texte (GRUB),
# LexCore demarre en mode texte VGA et tous ses essais passent encore (disques
# en -snapshot : rien n'est ecrit sur build/disque.img)
test-texte: all
	sh outils/test-texte.sh $(NOYAU) $(DISQUE)

# Un disque qui met plus de 30 s a repondre : refaire la commande, ne rien abimer
test-lent: all
	sh outils/test-lent.sh $(NOYAU) $(DISQUE) $(dir $(RACINE))

# "arret redemarrer" et la commande "eteindre" du shell : la machine repart, puis s'eteint
test-arret: all
	sh outils/test-arret.sh $(NOYAU) $(DISQUE) $(dir $(RACINE))

# La securite des vrais PC : la racine en memoire, et le disque du PC verrouille
MEMOIRE := $(dir $(RACINE))memoire.img
# avant toutes les regles qui s'en servent : plus bas, $(CLE) serait vide dans leurs dependances
CLE := build/lexos-cle.iso
$(MEMOIRE): $(DISQUE) outils/disque-memoire.sh outils/disque.sh
	sh outils/disque-memoire.sh $(RACINE) $@
test-verrou: all $(MEMOIRE)
	sh outils/test-verrou.sh $(NOYAU) $(MEMOIRE) $(dir $(RACINE))

# La souris et le clavier pendant le demarrage, avant que le multitache soit pret
test-impatient: all $(MEMOIRE)
	sh outils/test-impatient.sh $(NOYAU) $(MEMOIRE)

# La souris dans une fenetre : elle suit sans clic (vmmouse) ; et comme sur un vrai PC, sans vmmouse
test-souris: all $(CLE)
	sh outils/test-souris.sh $(CLE)

# Le resume du materiel, sur un PC complet et sur un PC sans disque ni PS/2
test-materiel: all $(MEMOIRE)
	sh outils/test-materiel.sh $(NOYAU) $(MEMOIRE) $(dir $(RACINE))

# Le temps : TSC, HPET ou aucun compteur, en emulation et sous KVM (2 secondes contre l'horloge CMOS)
test-horloge: all
	sh outils/test-horloge.sh $(NOYAU)

# L'ISO de la cle USB : LexOS en memoire, pour essayer sans installer, sur un PC BIOS ou UEFI
$(CLE): $(NOYAU) $(MEMOIRE) outils/iso.sh
	MEMOIRE=$(MEMOIRE) sh outils/iso.sh $(NOYAU) $@ vraie-machine bureau
iso-cle: $(CLE)
test-iso: all $(CLE)
	sh outils/test-iso.sh $(CLE) $(dir $(RACINE))

# LexOS dans une fenetre, pour essayer soi-meme (le disque est jete a la fin)
voir: all
	sh outils/voir.sh $(ISO) $(RACINE) $(dir $(RACINE))prefixe-wine

# Le serveur X (Xorg de Debian) : xterm, la souris, le clavier ; le dock, le terminal puis Fichiers, et le bureau, dans deux autres machines
test-x: all
	(sh outils/test-ecran.sh $(DISQUE) 15458; echo $$? > build/ecran.code) > build/ecran-essai.txt 2>&1 & \
	(sh outils/test-dock.sh $(DISQUE) 15456; echo $$? > build/dock.code; sh outils/test-terminal.sh $(DISQUE) 15456; echo $$? > build/terminal.code; sh outils/test-fichiers.sh $(DISQUE) 15456; echo $$? > build/fichiers.code; sh outils/test-bureau-wine.sh $(DISQUE) 15456; echo $$? > build/bureau-wine.code) > build/dock-essai.txt 2>&1 & \
	sh outils/test-x.sh $(DISQUE) $(MONITEUR); x=$$?; wait; cat build/dock-essai.txt build/ecran-essai.txt; \
	[ $$x = 0 ] && [ "$$(cat build/dock.code)" = 0 ] && [ "$$(cat build/ecran.code)" = 0 ] && [ "$$(cat build/terminal.code)" = 0 ] && [ "$$(cat build/fichiers.code)" = 0 ] && [ "$$(cat build/bureau-wine.code)" = 0 ]

# Le disque refuse une ecriture : ext2 doit passer en lecture seule (sur une copie du disque)
test-panne: all
	@echo "==> Panne du disque : une ecriture refusee, ext2 passe en lecture seule (copie du disque)"
	cp $(DISQUE) build/panne.img
	timeout 120 qemu-system-i386 -m 256 -kernel $(NOYAU) -drive file=build/panne.img,format=raw,if=none,id=disque \
	   -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0 \
	   -append "essais=panne sortie=qemu" -device isa-debug-exit,iobase=0xf4,iosize=1 -display none -serial stdio \
	   < /dev/null 2>&1 | tr -d '\r' | tee build/test-panne.txt | grep -aE "Panne|ext2 :|ECHEC|finis|Read-only" || true
	@grep -aq "Essais de la panne finis (0 en echec)" build/test-panne.txt || { echo "ECHEC : essais de la panne"; exit 1; }
	@dumpe2fs -h build/panne.img 2>/dev/null | grep -q "^Filesystem state: *clean with errors" \
	   || { echo "ECHEC : l'erreur n'est pas notee dans le superbloc"; exit 1; }
	@echo "  [ok] le superbloc dit \"avec erreurs\" : e2fsck verifiera tout"
	@e2fsck -fn build/panne.img > build/test-panne-e2fsck.txt 2>&1; c=$$?; \
	   if grep -qE "\?|Fix|Clear" build/test-panne-e2fsck.txt; then cat build/test-panne-e2fsck.txt; echo "ECHEC : e2fsck trouve des degats"; exit 1; fi; \
	   echo "  [ok] e2fsck (code $$c) : aucun degat, l'ecriture refusee n'a rien laisse a moitie"
	rm -f build/panne.img

# Le pilote de secours (ATA PIO) : disque branche en IDE, seulement les essais du disque
test-pio: all
	@echo "==> Le pilote de secours : disque en IDE, ATA PIO (essais du disque seulement)"
	timeout 120 $(QEMU_IDE) -append "disque=pio essais=disque sortie=qemu" -device isa-debug-exit,iobase=0xf4,iosize=1 \
	   -display none -serial stdio \
	   < /dev/null 2>&1 | tr -d '\r' | tee build/test-pio.txt | grep -aE "Disque|ECHEC|Ko/s|relus|finis" || true
	@grep -aq "Disque (ATA, PIO)" build/test-pio.txt || { echo "ECHEC : le pilote PIO n'a pas demarre"; exit 1; }
	@! grep -aq "ECHEC" build/test-pio.txt || { echo "ECHEC : un essai du pilote PIO a echoue"; exit 1; }
	e2fsck -fn $(DISQUE)

# Endurance : LexCore tourne MINUTES minutes, tour apres tour (trois /bin/endurance
# en meme temps qu'un essai Linux en tournante, le chaos un tour sur dix). Le noyau
# verifie apres chaque tour que toute la memoire est revenue ; e2fsck a la fin.
MINUTES ?= 20
test-endurance: all
	@echo "==> Endurance : $(MINUTES) minute(s) (build/test-endurance.txt)"
	sh outils/iso.sh $(NOYAU) build/endurance.iso endurance=$(MINUTES) sortie=qemu
	timeout $$(( $(MINUTES) * 60 + 900 )) qemu-system-i386 -m 256 -cdrom build/endurance.iso -boot d $(DISQUE_AHCI) \
	   -device isa-debug-exit,iobase=0xf4,iosize=1 -display none -serial stdio \
	   < /dev/null 2>&1 | tr -d '\r' | tee build/test-endurance.txt | grep -aE "^Tour|Endurance|ECHEC|code" || true
	@grep -aq "Essais d'endurance finis (0 en echec)" build/test-endurance.txt || { echo "ECHEC : l'endurance n'a pas fini juste"; exit 1; }
	@grep -aq "Ecran graphique .* (donne par le chargeur)" build/test-endurance.txt || { echo "ECHEC : l'endurance n'a pas roule en mode graphique"; exit 1; }
	e2fsck -fn $(DISQUE)

# Endurance avec Wine : comme test-endurance, mais sur un disque avec le dossier de
# Wine prepare ; le 1er tour puis un sur cinq lancent bonjour.exe et cmd.exe par Wine.
# Le dossier est prepare par test-wine (lance ici s'il manque).
test-endurance-wine: all
	@[ -f $(dir $(RACINE))prefixe-wine/.pret-wine ] || $(MAKE) --no-print-directory test-wine
	sh outils/endurance-wine.sh $(NOYAU) $(RACINE) $(dir $(RACINE))prefixe-wine $(MINUTES) build/test-endurance-wine.txt

# Les gros essais d'endurance : Xorg, ico, xclock, xeyes, deux xterm et le Bloc-notes
# de Wine a l'ecran, puis des allers-retours par le Portail (bonjour.exe, cmd.exe)
# pendant MINUTES minutes ; une photo de l'ecran a chaque retour (ni noir, ni fige).
test-endurance-x: all
	@[ -f $(dir $(RACINE))prefixe-wine/.pret-wine ] || $(MAKE) --no-print-directory test-wine
	sh outils/endurance-x.sh $(ISO) $(RACINE) $(dir $(RACINE))prefixe-wine $(MINUTES) build/test-endurance-x.txt

# Essai lent du chemin Wine, a rouler avant chaque version : bonjour.exe tape
# directement (le Portail le confie a Wine) et "wine cmd /c echo". Le dossier de
# Wine est prepare une fois (wineboot, 10 a 20 minutes) et garde a cote de la racine (prefixe-wine)
# tant que Wine ne change pas ; chaque essai roule sur un disque neuf.
test-wine: all
	sh outils/test-wine.sh $(NOYAU) $(DISQUE) $(dir $(RACINE))prefixe-wine $(RACINE)

clean:
	rm -rf build

.PHONY: test-souris test-impatient test-materiel test-horloge voir test-verrou iso-cle test-iso all run test test-pio test-panne test-texte test-arret test-lent test-x test-endurance test-endurance-wine test-endurance-x test-wine clean
