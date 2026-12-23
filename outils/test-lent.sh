#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - un disque qui met plus de 30 secondes a repondre (un hote tres charge, un
# vrai disque qui range son cache). QEMU freine les ecritures (block_set_io_throttle)
# pendant que LexCore copie un fichier. Deux machines en meme temps :
#   1. le frein est leve apres la premiere commande sans reponse : LexCore la refait,
#      la copie est juste et rien n'est perdu ;
#   2. le frein reste : ext2 passe en lecture seule, sans panique, le shell vit encore,
#      et le superbloc est intact.
# Usage : outils/test-lent.sh <noyau> <disque> <dossier de travail> <port du moniteur (et le suivant)>
NOYAU=$1
DISQUE=$2
PORT=${4:-45470}
echo "==> Un disque qui ne repond pas en 30 s (build/test-lent-*.txt)"
TRAVAIL=$(mktemp -d -p "$3")
trap 'kill $(cat "$TRAVAIL"/*.pid 2>/dev/null) 2>/dev/null; rm -rf "$TRAVAIL"' EXIT
machine() (   # $1 = bref | long, $2 = port du moniteur
    nom=$1; journal=build/test-lent-$1.txt
    cp --sparse=always "$DISQUE" "$TRAVAIL/$nom.img"
    mkfifo "$TRAVAIL/$nom"
    timeout 1200 qemu-system-i386 -m 256 -kernel "$NOYAU" -display none -serial stdio \
        -monitor tcp:127.0.0.1:"$2",server,nowait \
        -drive file="$TRAVAIL/$nom.img",format=raw,if=none,id=disque -device ahci,id=ahci -device ide-hd,drive=disque,bus=ahci.0 \
        < "$TRAVAIL/$nom" > "$journal" 2>&1 &
    echo $! > "$TRAVAIL/$nom.pid"
    exec 3> "$TRAVAIL/$nom"
    taper() { printf '%s\r' "$1" >&3; sleep 1.5; }
    frein() { echo "block_set_io_throttle disque 0 0 $1 0 0 0" | nc -q 1 127.0.0.1 "$2" > /dev/null; }
    attendre() {
        t=0
        until tr -d '\r' < "$journal" | grep -aqE "$1"; do
            sleep 1; t=$((t + 1))
            if [ $t -ge "$2" ]; then echo "  [ECHEC] ($nom) rien vu de \"$1\" apres $2 s"; return 1; fi
        done
    }
    attendre "LexCore est pret" 500 || exit
    taper "sh -i"
    frein 1000 "$2"
    taper "cp /bin/busybox /tmp/lent; echo copie=\$?"
    if [ "$nom" = bref ]; then
        attendre "sans reponse en 30 s" 200; frein 0 "$2"
    else
        attendre "lecture seule pour ne pas" 300; frein 0 "$2"
    fi
    attendre "^copie=" 200
    taper "cmp /bin/busybox /tmp/lent && echo copie-juste; echo encore=la"
    attendre "^encore=la" 60
    taper "exit"
    taper "eteindre"
    wait
)
machine bref "$PORT" & machine long $((PORT + 1)) & wait
echecs=0
verifier() {   # $1 machine, $2 motif, $3 quoi ; un motif qui commence par ! doit etre absent
    n=$(tr -d '\r' < "build/test-lent-$1.txt" | grep -acE "${2#!}")
    case "$2" in !*) [ "$n" -eq 0 ] ;; *) [ "$n" -gt 0 ] ;; esac &&
        echo "  [ok] $3" || { echo "  [ECHEC] $3"; echecs=$((echecs + 1)); }
}
verifier bref "sans reponse en 30 s" "une ecriture est restee plus de 30 s sans reponse"
verifier bref "refaite : reussie" "le port AHCI est remis a zero, et la commande refaite reussit"
verifier bref "^copie-juste" "la copie est juste, octet par octet"
verifier bref "!lecture seule pour" "ext2 n'est pas passe en lecture seule"
verifier long "refaite : sans succes" "le disque reste muet : la 2e fois echoue aussi"
verifier long "^encore=la" "ext2 passe en lecture seule, et LexCore tourne encore"
verifier long "!PANIQUE" "sans panique"
if e2fsck -fn "$TRAVAIL/bref.img" > build/test-lent-e2fsck-bref.txt 2>&1; then
    echo "  [ok] e2fsck : le disque est sain apres la commande refaite"
else
    echo "  [ECHEC] e2fsck (bref)"; head -8 build/test-lent-e2fsck-bref.txt; echecs=$((echecs + 1))
fi
if dumpe2fs -h "$TRAVAIL/long.img" 2>&1 | grep -q "^Filesystem state: *clean with errors"; then
    echo "  [ok] le superbloc est intact, et il dit \"avec erreurs\" : e2fsck verifiera tout"
else
    echo "  [ECHEC] le superbloc apres le disque muet :"; dumpe2fs -h "$TRAVAIL/long.img" 2>&1 | grep -iE "magic|state" ; echecs=$((echecs + 1))
fi
if [ $echecs -ne 0 ]; then echo "ECHEC : le disque lent ($echecs)"; exit 1; fi
