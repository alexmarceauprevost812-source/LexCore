#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - une photo du demarrage de la cle USB (QEMU screendump, PPM).
# Usage : outils/photo-iso.py console|accueil|bureau <photo>
#   console : du texte sur fond noir ;
#   accueil : le logo LexOS en neon, au centre d'un ecran noir ; ecrit sa luminosite ;
#   bureau  : le fond de lexos-fond (sa courbe orange, son logo), la barre des taches et le dock.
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


def orange(c):
    return c[0] > 150 and c[0] > c[1] + 50 > c[2] + 60


if quoi == "accueil":
    # tout est noir, sauf une bande au milieu, ou les traits du logo sont orange
    bords = max(max(rvb(x, y)) for y in list(range(0, 180, 9)) + list(range(600, h, 9)) for x in range(0, l, 9))
    traits = [rvb(x, y) for y in range(240, 500, 2) for x in range(160, 860, 2)]
    traits = [c[0] for c in traits if c[0] > 30 and c[0] > c[1] > c[2]]
    if bords > 8 or len(traits) < 1500:
        sys.exit("pas l'accueil : bords %d, %d points du logo" % (bords, len(traits)))
    print(max(traits))
    sys.exit(0)

courbe = sum(orange(rvb(x, y)) for y in range(h * 6 // 10, h - 60, 2) for x in range(0, l - 90, 2))
titre = sum(min(rvb(x, y)) > 200 for y in range(18, 48) for x in range(74, 190))
barre = sum(rvb(x, h - 40) == (0xff, 0x6a, 0) for x in range(l))
heure = sum(min(rvb(x, y)) > 180 for y in range(h - 32, h - 6) for x in range(l - 58, l - 2))
dock = sum(min(rvb(x, y)) > 100 for y in range(260, 276) for x in range(l - 70, l - 2))
if not (courbe > 600 and titre > 500 and barre == l and heure > 40 and dock > 20):
    sys.exit("pas le bureau : courbe %d, titre %d, barre %d, heure %d, dock %d" % (courbe, titre, barre, heure, dock))
