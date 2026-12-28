#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos du dock (outils/test-dock.sh).
# Usage : outils/photo-dock.py <debut du nom des photos>
import sys

echecs = 0
ORANGE = (0xff, 0x6a, 0x00)
CADRE = (0xb8, 0x4a, 0x00)
G = 948                                     # le bord gauche du dock, large de 72 (bureau/dock-linux.c)
CONTOUR, TUILE, VIF, ECLAIRE = (0x2c,) * 3, (0x14,) * 3, (0xff, 0x6a, 0x1a), (0x9a, 0x4a, 0x1e)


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
    nu, survol, agrandi, fenetres, quarante, cinq, dehors, fin, fin2, debut, debut2, court = (
        lire(n) for n in "nu survol agrandi fenetres quarante cinq dehors fin fin2 debut debut2 court".split())
except (OSError, ValueError, IndexError) as e:
    print("  [ECHEC] les photos du dock manquent (%s)" % e)
    sys.exit(1)


def bornes(p):
    """Le haut et le bas du dock, au milieu (984) : il est un peu plus clair que le fond d'ecran."""
    vus = [y for y in range(768) if sum(p(984, y)) > 40]
    return (vus[0], vus[-1] + 1) if vus else (0, 0)


def orange(c):
    return c[0] > 150 and c[0] > c[1] + 50 > c[2] + 60


def compter(p, x0, y0, x1, y1, f):
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if f(p(x, y)))


def tuiles(p):
    """Le contour de chaque tuile entiere, de haut en bas (une tuile de 50 points tous les 60)."""
    haut, bas = bornes(p)
    return [p(984, y + 5) for y in range(haut + 16, bas - 16 - 59, 60) if p(964, y + 30) in (TUILE, (0x24, 0x1a, 0x14))]


def premiere(p):
    """L'application du haut, par la couleur de son icone (#28c878 pour la 1re, +5 -4 a chacune)."""
    r, v, b = p(976, bornes(p)[0] + 16 + 38)          # sous la lueur de la fleche, a cote de la lettre
    i = round((r - 40) / 5)
    return i + 1 if abs(r - 40 - 5 * i) <= 1 and abs(v - 200 + 4 * i) <= 2 and abs(b - 0x78) <= 2 else None


def fleches(p):
    """(celle du haut, celle du bas)"""
    haut, bas = bornes(p)
    return tuple(compter(p, 980, y, 988, y + 1, lambda c: c == (0xff, 0xb0, 0x60)) > 4 for y in (haut + 9, bas - 10))


def pareil(a, b, x0, y0, x1, y1):
    return all(a(x, y) == b(x, y) for y in range(y0, y1) for x in range(x0, x1))


voir(not any(nu(x, 728) == ORANGE for x in range(1024)), "plus de barre en bas, du cote Linux")
voir(bornes(nu) == (218, 550), "le dock est a droite, centre en hauteur (de %d a %d)" % bornes(nu))
voir(len(tuiles(nu)) == 5 and all(compter(nu, 970, y, 998, y + 28, orange) > 60 for y in (250, 310, 430, 490)),
     "il a ses 5 applications, avec leur dessin orange (%d)" % len(tuiles(nu)))
bulle = compter(survol, 850, 252, 936, 278, lambda c: min(c) > 200)
voir(tuiles(survol) == [ECLAIRE] + tuiles(nu)[1:] and bulle > 60 and pareil(nu, survol, G, 300, 1024, 550),
     "sous la souris, la tuile s'eclaire, elle seule, et son nom s'ecrit a cote (%d points)" % bulle)
voir(all(agrandi(943, y) == CADRE for y in range(40, 760)) and agrandi(400, 767) == CADRE and pareil(agrandi, nu, 944, 0, 947, 768),
     "une fenetre agrandie touche la bande du dock et le bas de l'ecran, sans recouvrir le dock")
voir(bornes(fenetres) == (128, 640) and tuiles(fenetres)[5:7] == [TUILE and (0x26,) * 3] * 2 and tuiles(fenetres)[7] == VIF
     and compter(fenetres, 966, 128 + 16 + 300, 1002, 128 + 16 + 301, orange) + compter(fenetres, 966, 128 + 15 + 300, 1002, 128 + 16 + 300, orange) > 20,
     "trois fenetres : trois tuiles de plus, sous un trait ; seule la derniere, qui a le clavier, est allumee")
voir(bornes(quarante) == (8, 760), "40 applications : le dock prend toute sa hauteur, sans redemarrer (%d a %d)" % bornes(quarante))
voir(premiere(quarante) == 1 and fleches(quarante) == (False, True), "la premiere est en haut (%s), et la fleche du bas dit qu'il en reste" % premiere(quarante))
voir(premiere(cinq) == 6 and fleches(cinq) == (True, True), "5 crans de roulette : la 6e est en haut (%s), une fleche de chaque cote" % premiere(cinq))
voir(premiere(dehors) == 6 and not pareil(cinq, dehors, 105, 265, 330, 350), "la roulette sur le xterm le fait defiler, pas le dock (%s)" % premiere(dehors))
voir(pareil(dehors, fin, 105, 265, 330, 350), "la roulette sur le dock ne fait pas defiler le xterm")
# la bulle du nom, a gauche de la tuile : ses lettres claires (derriere, le terminal agrandi est noir comme elle)
noms = [y for y in range(200, 420) if any(min(fin(x, y)) > 150 for x in range(872, 936))]
voir(len(noms) > 5 and abs((noms[0] + noms[-1]) / 2 - 294) < 4, "apres le defilement, le nom est a la hauteur de sa tuile (%s)" % noms[:1])
voir(premiere(fin) == 33 and fleches(fin) == (True, False), "au bout : la 33e en haut (%s), plus de fleche en bas" % premiere(fin))
voir(pareil(fin, fin2, G, 0, 1024, 768), "un cran de plus ne bouge rien")
voir(premiere(debut) == 1 and fleches(debut) == (False, True) and pareil(debut, debut2, G, 0, 1024, 768),
     "de retour au debut (%s), un cran de plus ne bouge rien non plus" % premiere(debut))
voir(bornes(court) == (68, 700), "dock-linux.conf redevenu court : le dock aussi (%d a %d)" % bornes(court))
sys.exit(1 if echecs else 0)
