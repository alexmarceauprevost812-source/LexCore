#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - l'ISO de la cle USB (make test-iso) : la meme image, branchee comme une vraie
# cle USB, sur trois PC a la fois, chacun avec un disque a lui :
#   bios : SeaBIOS ;
#   uefi : OVMF, le micrologiciel UEFI libre ;
#   nu   : UEFI, sans controleur PS/2 ni port serie, comme bien des PC recents.
# Personne ne tape rien : le menu de GRUB part seul, la console s'affiche, puis le logo
# anime (il doit changer de luminosite d'une photo a l'autre), puis le bureau.
# Le disque de chaque PC doit rester identique, octet pour octet (sha256).
# Usage : outils/test-iso.sh <iso> <dossier de travail>
set -u
ISO=$1
T=$(mktemp -d -p "$2")
trap 'kill $(cat "$T"/*.pid 2>/dev/null) 2>/dev/null; rm -rf "$T"' EXIT
echo "==> La cle USB : la meme ISO en BIOS et en UEFI (build/test-iso-*.txt, build/iso-*.ppm)"
OVMF=/usr/share/OVMF
[ -f $OVMF/OVMF_CODE_4M.fd ] || { echo "ECHEC : il manque OVMF (paquet ovmf)"; exit 1; }
dd if=/dev/urandom of="$T/pc.img" bs=1M count=64 status=none
AVANT=$(sha256sum < "$T/pc.img")

un() {   # nom, port du moniteur, options de QEMU
    n=$1; port=$2; shift 2
    cp "$T/pc.img" "$T/$n.img"; cp $OVMF/OVMF_VARS_4M.fd "$T/$n.vars"
    echo "aucune photo de la console" > "$T/$n.console"
    rm -f "build/iso-$n-accueil.ppm" "build/iso-$n-console.ppm" "build/iso-$n-bureau.ppm"; : > "build/test-iso-$n.txt"
    qemu-system-x86_64 -m 1024 -display none -no-reboot -monitor tcp:127.0.0.1:$port,server,nowait \
        -drive file="$ISO",format=raw,if=none,id=cle,readonly=on -device qemu-xhci -device usb-storage,drive=cle,bootindex=0 \
        -drive file="$T/$n.img",format=raw,if=none,id=pc -device ahci,id=sata -device ide-hd,drive=pc,bus=sata.0 \
        "$@" < /dev/null > "$T/$n.qemu" 2>&1 &
    echo $! > "$T/$n.pid"
    console=1; bureau=1; rafale=0; debut=$(date +%s)
    while [ $(($(date +%s) - debut)) -lt ${ATTENTE:-240} ] && kill -0 $(cat "$T/$n.pid") 2>/dev/null; do
        vu=0; grep -aq "Pages physiques" "build/test-iso-$n.txt" && vu=1
        printf 'screendump %s\n' "$T/$n.ppm" | nc -q 1 127.0.0.1 $port > /dev/null 2>&1
        # le journal lu avant la photo : elle montre au moins ce qui y est (et plus le menu de GRUB)
        # la console n'est cherchee qu'avant le logo : apres lui, elle ne revient plus, et le bureau a moitie
        # dessine (sa grande horloge blanche sur du noir) passerait pour une console aux cases blanches
        if [ $console != 2 ] && [ $rafale = 0 ] && { [ $n = nu ] || [ $vu = 1 ]; }; then
            python3 outils/photo-iso.py console "$T/$n.ppm" 2> "$T/$n.pas"; r=$?
            [ $n = nu ] && [ $r = 2 ] && r=1    # sans journal, le menu de GRUB peut passer pour des cases blanches
            if [ $r != 1 ] && { [ $console = 1 ] || [ $r = 2 ]; }; then
                console=$r; cp "$T/$n.ppm" "build/iso-$n-console.ppm"; cp "$T/$n.pas" "$T/$n.console"
            fi
        fi
        if [ $rafale = 0 ] && python3 outils/photo-iso.py accueil "$T/$n.ppm" >> "$T/$n.accueil" 2> /dev/null; then
            # le logo est la, pour 6 secondes : dix photos de suite, par une seule connexion
            rafale=1; cp "$T/$n.ppm" "build/iso-$n-accueil.ppm"
            for i in 0 1 2 3 4 5 6 7 8 9; do printf 'screendump %s\n' "$T/$n-$i.ppm"; sleep 0.3; done |
                nc -q 1 127.0.0.1 $port > /dev/null 2>&1
            for i in 0 1 2 3 4 5 6 7 8 9; do python3 outils/photo-iso.py accueil "$T/$n-$i.ppm" >> "$T/$n.accueil" 2> /dev/null; done
        fi
        if python3 outils/photo-iso.py bureau "$T/$n.ppm" 2> "$T/$n.pourquoi"; then
            cp "$T/$n.ppm" "build/iso-$n-bureau.ppm"; bureau=0; break
        fi
        sleep 0.5
    done
    echo "$console $bureau $(($(date +%s) - debut))" > "$T/$n.fait"
    printf 'quit\n' | nc -q 1 127.0.0.1 $port > /dev/null 2>&1
    wait
    sha256sum < "$T/$n.img" > "$T/$n.apres"
}
EFI="-drive if=pflash,format=raw,readonly=on,file=$OVMF/OVMF_CODE_4M.fd -drive if=pflash,format=raw,file=$T"
un bios 15531 -serial file:build/test-iso-bios.txt &
un uefi 15532 $EFI/uefi.vars -serial file:build/test-iso-uefi.txt &
un nu 15533 -machine q35,i8042=off $EFI/nu.vars -serial none &
wait
echecs=0
dire() { if [ "$1" = 0 ]; then echo "  [ok] $2"; else echo "  [ECHEC] $2"; echecs=$((echecs + 1)); fi; }
for n in bios uefi nu; do
    read -r console bureau secondes < "$T/$n.fait"
    dire $console "$n : la console est a l'ecran"
    vues=$(sort -un "$T/$n.accueil" | tr '\n' ' ')
    [ "$(echo $vues | wc -w)" -ge 3 ]; dire $? "$n : le logo LexOS s'anime avant le bureau (luminosites : $vues)"
    dire $bureau "$n : le bureau est a l'ecran, tout seul, apres $secondes s"
    [ $console = 0 ] || cat "$T/$n.console"
    [ $bureau = 0 ] || cat "$T/$n.pourquoi" "$T/$n.qemu"
    [ "$(cat "$T/$n.apres")" = "$AVANT" ]; dire $? "$n : le disque du PC est identique, octet pour octet (sha256)"
done
for c in "bios BIOS" "uefi UEFI"; do
    set -- $c
    tr -d '\r' < build/test-iso-$1.txt > "$T/j"
    grep -aq "Demarre par : $2" "$T/j"; dire $? "$1 : le noyau sait qu'il a demarre par $2"
    grep -aq "VERROUILLE en lecture seule" "$T/j"; dire $? "$1 : le disque du PC est vu, et verrouille"
    ! grep -aqE "ECHEC|PANIQUE|en echec" "$T/j"; dire $? "$1 : aucun essai du demarrage en echec"
done
if [ $echecs -ne 0 ]; then echo "ECHEC : la cle USB ($echecs)"; exit 1; fi
echo "==> La cle USB : tout est juste"
