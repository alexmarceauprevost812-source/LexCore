#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - la souris dans la fenetre d'une machine virtuelle. Deux machines en meme temps :
#   absolue : la fenetre donne la position exacte (vmmouse) : le pointeur de LexOS y va, un
#             clic tombe juste, et les petits pas d'une souris PS/2 marchent encore ;
#   ps2     : pas de vmmouse (comme un vrai PC) : les petits pas et le clic marchent pareil.
# Usage : outils/test-souris.sh <iso de la cle USB> [<port QMP>]    (ACCEL=kvm : plus vite)
ISO=$1
PORT=${2:-15543}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p build
echo "==> La souris dans une fenetre : sans clic, au point pres (build/souris-*.ppm)"
un() {   # nom, port, options de la machine
    qemu-system-i386 -accel "${ACCEL:-tcg}" -machine "pc$3" -m 1024 -cdrom "$ISO" -boot d -display none \
        -qmp tcp:127.0.0.1:$2,server,nowait -serial file:build/test-souris-$1.txt < /dev/null > "$T/$1.qemu" 2>&1 & q=$!
    python3 outils/souris-qmp.py $1 $2 > "$T/$1.dit" 2>&1; echo $? > "$T/$1.code"
    kill $q 2> /dev/null; wait $q 2> /dev/null
}
un absolue $PORT "" &
un ps2     $((PORT + 1)) ",vmport=off" &
wait
cat "$T/absolue.dit" "$T/ps2.dit"
[ "$(cat "$T/absolue.code")$(cat "$T/ps2.code")" = 00 ] || { cat "$T"/*.qemu; echo "ECHEC : la souris dans une fenetre"; exit 1; }
echo "==> La souris dans une fenetre : tout est juste"
