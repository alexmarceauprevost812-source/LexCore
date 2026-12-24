#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos du dock (outils/test-dock.sh).
# Usage : outils/photo-dock.py <debut du nom des photos>
import sys

echecs = 0
ORANGE = (0xff, 0x6a, 0x00)
CADRE = (0xb8, 0x4a, 0x00)
G = 952                                     # le bord gauche du dock (bureau/dock.c)
BAS_UTILE = 728                             # le haut de la barre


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


try:
    nu, survol, agrandi, quarante, cinq, dehors, fin, fin2, debut, debut2, court = (
        lire(n) for n in "nu survol agrandi quarante cinq dehors fin fin2 debut debut2 court".split())
except (OSError, ValueError, IndexError) as e:
    print("  [ECHEC] les photos du dock manquent (%s)" % e)
    sys.exit(1)


def bornes(p):
    """Le haut et le bas du dock : son contour gris, sur le bord gauche (coins ronds : 14 points de moins)."""
    vus = [y for y in range(BAS_UTILE) if sum(abs(a - b) for a, b in zip(p(G, y), (0x4a, 0x4d, 0x55))) < 12]
    return (vus[0] - 14, vus[-1] + 15) if len(vus) > 30 else (0, 0)


def orange(c):
    return c[0] > 150 and c[0] > c[1] + 50 > c[2] + 60


def compter(p, x0, y0, x1, y1, f):
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if f(p(x, y)))


def noms(p, haut, bas):
    """Combien d'applications ont leur nom ecrit sous leur icone (68 points par application)."""
    return sum(compter(p, G + 2, y + 48, 1022, y + 64, lambda c: min(c) > 100) > 20 for y in range(haut + 16, bas - 20, 68))


def premiere(p):
    """L'application du haut, par la couleur de son icone (#28c878 pour la 1re, +5 -4 a chacune)."""
    r, v, b = p(971, 8 + 16 + 4 + 30)          # sous la lueur de la fleche
    i = round((r - 40) / 5)
    return i + 1 if abs(r - 40 - 5 * i) <= 1 and abs(v - 200 + 4 * i) <= 2 and abs(b - 0x78) <= 2 else None


def fleches(p):
    """(celle du haut, celle du bas)"""
    return tuple(compter(p, 984, y, 992, y + 1, lambda c: c == (0xff, 0xb0, 0x60)) > 4 for y in (8 + 9, 720 - 10))


def pareil(a, b, x0, y0, x1, y1):
    return all(a(x, y) == b(x, y) for y in range(y0, y1) for x in range(x0, x1))


voir(all(nu(x, 728) == ORANGE for x in range(1024)) and compter(nu, 0, 756, 1024, 764, lambda c: sum(c) < 60) > 7000,
     "la barre est en bas, noire, avec son lisere orange d'un bord a l'autre")
haut, bas = bornes(nu)
voir((haut, bas) == (212, 516), "le dock est a droite, centre entre le haut de l'ecran et la barre (de %d a %d)" % (haut, bas))
voir(noms(nu, haut, bas) == 4 or noms(nu, haut, bas) == 3 and compter(nu, G + 2, 328, 1022, 344, lambda c: min(c) > 60) > 20,
     "il a ses 4 applications, avec leur nom")
gris = {nu(x, y)[0] for y in range(130, 330, 3) for x in range(450, 800, 3)}
courbe = compter(nu, 0, 450, 944, 700, orange)
voir(len(gris) > 25 and courbe > 2500, "le fond : du metal brosse (%d gris) et la courbe orange (%d points)" % (len(gris), courbe))
voir(compter(nu, 20, 14, 64, 58, orange) > 350 and compter(nu, 74, 18, 190, 48, lambda c: min(c) > 200) > 500,
     "le logo LexOS, avec son L orange, est en haut a gauche")
a, b = (compter(p, 963, 232, 1013, 282, orange) for p in (nu, survol))
voir(b > a + 400 and pareil(nu, survol, G, 300, 1024, 516), "sous la souris, l'icone s'eclaire en orange (%d -> %d points), et elle seule" % (a, b))
voir(all(agrandi(943, y) == CADRE for y in range(40, 720)) and pareil(agrandi, nu, 944, 0, 951, 728)
     and pareil(agrandi, nu, G, 212, 1024, 516) and all(agrandi(x, 728) == ORANGE for x in range(1024)),
     "une fenetre agrandie touche la bande du dock et la barre, sans les recouvrir")
voir(bornes(quarante)[0] == 8 and bornes(quarante)[1] == 720, "40 applications : le dock prend toute sa hauteur, sans redemarrer (%d a %d)" % bornes(quarante))
voir(premiere(quarante) == 1 and fleches(quarante) == (False, True), "la premiere est en haut (%s), et la fleche du bas dit qu'il en reste" % premiere(quarante))
voir(premiere(cinq) == 6 and fleches(cinq) == (True, True), "5 crans de roulette : la 6e est en haut (%s), une fleche de chaque cote" % premiere(cinq))
voir(premiere(dehors) == 6 and not pareil(cinq, dehors, 105, 265, 330, 350), "la roulette sur le xterm le fait defiler, pas le dock (%s)" % premiere(dehors))
voir(pareil(dehors, fin, 105, 265, 330, 350), "la roulette sur le dock ne fait pas defiler le xterm")
voir(premiere(fin) == 31 and fleches(fin) == (True, False), "au bout : la 31e en haut (%s), plus de fleche en bas" % premiere(fin))
voir(pareil(fin, fin2, G, 0, 1024, 728), "un cran de plus ne bouge rien")
voir(premiere(debut) == 1 and fleches(debut) == (False, True) and pareil(debut, debut2, G, 0, 1024, 728),
     "de retour au debut (%s), un cran de plus ne bouge rien non plus" % premiere(debut))
voir(bornes(court) == (212, 516), "dock.conf redevenu court : le dock aussi (%d a %d)" % bornes(court))
sys.exit(1 if echecs else 0)
