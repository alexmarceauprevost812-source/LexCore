#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - une photo du demarrage de la cle USB (QEMU screendump, PPM).
# Usage : outils/photo-iso.py console|bureau <photo>
#   console : du texte sur fond noir ;
#   bureau  : le degrade bleu de lexos-fond, son titre au centre, et la barre des taches.
# Le code de sortie dit si c'est bien ca (test-iso attend le bureau en reessayant) ;
# 2 : la console est la, mais abimee (test-iso n'essaie plus : c'est un echec).
import sys

quoi, chemin = sys.argv[1:]
try:
    d = open(chemin, "rb").read()
    entete = d.split(maxsplit=4)
    l, h = int(entete[1]), int(entete[2])
    px = d[len(d) - l * h * 3:]
except (OSError, ValueError, IndexError):
    sys.exit("photo illisible")


def rvb(x, y):
    return tuple(px[(y * l + x) * 3:(y * l + x) * 3 + 3])


if quoi == "console":
    points = [rvb(x, y) for y in range(0, h, 3) for x in range(0, l, 3)]
    noirs = sum(max(p) < 16 for p in points) / len(points)
    clairs = sum(max(p) > 140 for p in points) / len(points)
    # une case toute claire : la memoire du mode texte relue de travers (des FF)
    blocs = sum(all(min(rvb(x + i, y + j)) > 100 for i in (0, 7) for j in (0, 15)) for y in range(16, h - 15, 16) for x in range(0, l - 7, 8))
    if noirs > 0.75 and blocs:
        print("%d cases blanches dans la console" % blocs, file=sys.stderr)
        sys.exit(2)
    sys.exit(0 if noirs > 0.75 and clairs > 0.005 else
             "pas la console : %.2f noir, %.3f clair, %d cases blanches" % (noirs, clairs, blocs))
# le fond : bleu, lisse d'un bord a l'autre, plus clair en bas qu'en haut
haut, bas = [rvb(x, 60) for x in (40, 300, 900)], [rvb(x, h - 60) for x in (40, 300, 900)]
bleu = all(p[2] > p[0] + 10 for p in haut + bas) and max(haut) != min(bas) and sum(bas[0]) > sum(haut[0]) + 20
titre = sum(min(rvb(x, y)) > 200 for y in range(h // 2 - 60, h // 2 + 10) for x in range(l // 2 - 140, l // 2 + 140))
barre = rvb(500, h - 15)
heure = sum(min(rvb(x, y)) > 180 for y in range(h - 26, h - 6) for x in range(l - 64, l - 8))
if not (bleu and titre > 1500 and sum(barre) < sum(bas[0]) and heure > 40):
    sys.exit("pas le bureau : fond %s %s, titre %d, barre %s, heure %d" % (haut[0], bas[0], titre, barre, heure))
