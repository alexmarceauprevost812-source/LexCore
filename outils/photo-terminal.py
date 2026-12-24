#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos de LexOS Pro Terminal (outils/test-terminal.sh).
# Sa fenetre est en (64, 140), 860 x 560 (bureau/pro-terminal.c).
# Usage : outils/photo-terminal.py <debut du nom des photos>
import sys

echecs = 0
VIF, PAPIER, NOIR = (0xff, 0x6a, 0x1a), (0xf0, 0xee, 0xe6), (0, 0, 0)


def voir(ok, quoi):
    global echecs
    print("  [%s] %s" % ("ok" if ok else "ECHEC", quoi))
    echecs += not ok


def lire(nom):
    with open("%s-%s.ppm" % (sys.argv[1], nom), "rb") as f:
        d = f.read()
    l, h = (int(n) for n in d.split(maxsplit=4)[1:3])
    if (l, h) != (1024, 768):
        raise ValueError("%s : %d x %d" % (nom, l, h))
    px = d[len(d) - l * h * 3:]
    return lambda x, y: tuple(px[(y * l + x) * 3:(y * l + x) * 3 + 3])


def compter(p, x0, y0, x1, y1, f):
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if f(p(x, y)))


def orange(c):
    return c[0] > 180 and c[0] > c[1] + 80 and c[1] > c[2] + 30


try:
    erreur, travaille, repos, menu, jour, onglets, reste = (
        lire(n) for n in "erreur travaille repos menu jour onglets reste".split())
except (OSError, ValueError, IndexError) as e:
    print("  [ECHEC] les photos du terminal manquent (%s)" % e)
    sys.exit(1)

logo = compter(erreur, 72, 208, 500, 320, lambda c: c == (0xff, 0x87, 0x00))
voir(logo > 5000 and erreur(800, 660) == NOIR and compter(erreur, 76, 150, 140, 170, orange) > 60,
     "LEXOS PRO en haut, et la banniere LEXOS en orange sur noir (%d points)" % logo)
rouge = compter(erreur, 72, 330, 500, 670, lambda c: c[0] > 200 and c[1] < 90 and c[2] < 100)
voir(rouge > 150, "une commande inconnue : le message et la fleche sont en rouge (%d points)" % rouge)
bateau, quai = (compter(p, 736, 181, 828, 202, orange) for p in (travaille, repos))
voir(bateau > 60 and quai == 0, "le bateau est la pendant le travail, et s'en va apres (%d points, puis %d)" % (bateau, quai))
voir(menu(743, 217) == VIF and menu(673, 217) != VIF, "Parametres : le menu est ouvert, Nuit est choisi")
voir(jour(200, 660) == PAPIER and jour(800, 660) == PAPIER and max(jour(600, 145)) < 40
     and all(menu(x, 355) != PAPIER and jour(x, 355) == PAPIER for x in range(860, 910)),
     "Jour : les deux volets passent au papier clair, la barre reste noire, et un clic ailleurs a referme le menu")
sombre = compter(jour, 350, 330, 900, 600, lambda c: max(c) < 60)
voir(sombre > 150, "ce qui etait deja ecrit devient fonce, donc reste lisible (%d points)" % sombre)
voir([p(x, 140) == VIF for p in (jour, onglets) for x in (190, 340)] == [True, False, False, True], "Ctrl+B T : le trait orange passe au deuxieme onglet")
voir(all(reste(x, 660) == PAPIER for x in range(80, 910)), "le volet qui reste prend toute la place")
sys.exit(1 if echecs else 0)
