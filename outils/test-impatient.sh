#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - quelqu'un d'impatient : il bouge la souris, clique et tape PENDANT le demarrage.
# Deux machines en meme temps, en mode vraie-machine (comme la cle USB) : l'une ne recoit que
# la souris, l'autre que le clavier (des lettres, Entree et Ctrl+C). Du premier instant du
# noyau jusqu'a "LexCore est pret", sans arret. Il doit y arriver, sans panique ni echec.
# Usage : outils/test-impatient.sh <noyau> <image du disque en memoire>
NOYAU=$1; IMAGE=$2
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p build
echo "==> Souris et clavier pendant le demarrage (build/test-impatient-*.txt)"
un() {   # nom, port du moniteur, commandes a repeter (separees par |)
    n=$1; port=$2; J=build/test-impatient-$n.txt; : > "$J"
    qemu-system-i386 -m 512 -kernel "$NOYAU" -initrd "$IMAGE" -append "vraie-machine" -display none -no-reboot \
        -monitor tcp:127.0.0.1:$port,server,nowait -serial file:"$J" < /dev/null > "$T/$n.qemu" 2>&1 & q=$!
    fin() { grep -aqE "LexCore est pret|PANIQUE" "$J" 2> /dev/null || ! kill -0 $q 2> /dev/null; }
    i=0; while [ $i -lt 100 ] && ! grep -aq "LexCore v" "$J" 2> /dev/null; do sleep 0.1; i=$((i + 1)); done
    i=0
    while [ $i -lt 900 ] && ! fin; do                # une seule connexion au moniteur, 20 gestes par seconde
        printf '%s\n' "$3" | tr '|' '\n'; sleep 0.1; i=$((i + 1)); echo $i > "$T/$n.gestes"
    done | nc -q 1 127.0.0.1 $port > /dev/null 2>&1
    kill $q 2> /dev/null; wait $q 2> /dev/null
    gestes=$(cat "$T/$n.gestes" 2> /dev/null || echo 0)
    if grep -aq "LexCore est pret" "$J" && ! grep -aqE "PANIQUE|\[ECHEC\]" "$J" && [ "$gestes" -ge 20 ]; then
        echo "  [ok] $n : le demarrage va au bout ($gestes rafales de gestes)"
    else
        echo "  [ECHEC] $n ($gestes rafales) :"; grep -aE -A3 "PANIQUE|\[ECHEC\]" "$J" | head -8; tail -n 2 "$J"; cat "$T/$n.qemu"
    fi > "$T/$n.dit"
}
un souris  15541 "mouse_move 7 3|mouse_button 1|mouse_move -7 -3|mouse_button 0" &
un clavier 15542 "sendkey a|sendkey ret|sendkey ctrl-c" &
wait
cat "$T/souris.dit" "$T/clavier.dit"
! grep -q ECHEC "$T/souris.dit" "$T/clavier.dit" || { echo "ECHEC : souris et clavier pendant le demarrage"; exit 1; }
echo "==> Souris et clavier pendant le demarrage : tout est juste"
