#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos de Fichiers (outils/test-fichiers.sh).
# Sa fenetre est en (64, 140), 880 x 600 (bureau/fichiers.c) ; la 2e, celle de la corbeille, en (64, 164) :
# lexos-fenetres la garde a gauche du dock et au-dessus du bas de l'ecran.
# Usage : outils/photo-fichiers.py <debut du nom des photos>
import sys

echecs = 0
FOND, PANNEAU = (0x09, 0x0a, 0x0c), (0x18, 0x1b, 0x20)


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


def clair(c):
    return min(c) > 150


try:
    liste, question, icones, corbeille, vider = (lire(n) for n in "liste question icones corbeille vider".split())
except (OSError, ValueError, IndexError) as e:
    print("  [ECHEC] les photos de Fichiers manquent (%s)" % e)
    sys.exit(1)


def rangees(p, x0, x1, y0, y1):
    """Le haut de chaque rangee de texte clair, entre deux hauteurs."""
    hauts, avant = [], False
    for y in range(y0, y1):
        ici = any(clair(p(x, y)) for x in range(x0, x1))
        if ici and not avant:
            hauts.append(y)
        avant = ici
    return hauts


noms = rangees(liste, 121, 300, 305, 660)
voir(len(noms) == 7 and liste(500, 500) == FOND and not orange(liste(500, 500)),
     "la liste : quatre dossiers et trois fichiers, un nom par rangee %s" % noms)
voir(orange(question(500, 500)) and compter(question, 300, 380, 770, 560, orange) > 2000,
     "Suppr : une question au milieu, avec son bouton orange")
dossiers = [compter(icones, 121 + 108 * k, 303, 163 + 108 * k, 345, orange) for k in range(7)]
en_liste = [compter(liste, 121 + 108 * k, 303, 163 + 108 * k, 345, orange) for k in range(5)]
voir(all(n > 500 for n in dossiers[:5]) and max(en_liste) < 200 and len(rangees(icones, 90, 900, 352, 372)) == 1,
     "la vue en icones : cinq grands dossiers orange, cote a cote, leur nom dessous %s (en liste : %s)" % (dossiers, en_liste))
jetes = rangees(corbeille, 121, 300, 329, 684)
voir(len(jetes) == 2 and compter(corbeille, 698, 270, 774, 298, orange) > 100,
     "la corbeille : les deux fichiers jetes, et « Corbeille » allume en haut %s" % jetes)
voir(orange(vider(530, 508)) and not orange(vider(505, 508)) and not orange(vider(630, 508)) and vider(470, 474) == PANNEAU,
     "Vider la corbeille : la question, et c'est Annuler, le bouton court, qui est en orange")
sys.exit(1 if echecs else 0)
