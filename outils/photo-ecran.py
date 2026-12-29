#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos du bureau du cote Linux (outils/test-ecran.sh).
# Usage : outils/photo-ecran.py <debut du nom des photos>
import sys

echecs = 0
VIF = (0xff, 0x6a, 0x1a)
SOMBRE = (0x7a, 0x2a, 0x06)
TUILE = (0x14, 0x14, 0x14)
XS, YS = (96, 315, 534, 753), (178, 289)            # le coin de chaque tuile, de 72 points (bureau/ecran.c)
CHERCHER = 674                                      # le haut de la barre "chercher", de 54 points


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
    nu, script, deux, capture, survol, ouvert, cherche, echap, dehors, question, wine, retour, pages, page2, page2b, page1, arret, arret2, vers_wine, vers_linux, fini = (
        lire(n) for n in "nu script deux capture survol ouvert cherche echap dehors question wine retour pages page2 page2b page1 arret arret2 passe-wine passe-linux passe-fini".split())
except (OSError, ValueError, IndexError) as e:
    print("  [ECHEC] les photos du bureau manquent (%s)" % e)
    sys.exit(1)


def compter(p, x0, y0, x1, y1, f):
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if f(p(x, y)))


def blanc(c):
    return min(c) > 200


def vif(c):
    return c[0] > 150 and c[0] > c[1] + 50 > c[2] + 60


def pareil(a, b, x0, y0, x1, y1):
    return all(a(x, y) == b(x, y) for y in range(y0, y1) for x in range(x0, x1))


def tuiles(p):
    """Les tuiles completes, par rangee : le fond uni, un dessin orange dedans, un nom dessous."""
    return [sum(p(x + 10, y + 36) == TUILE and compter(p, x + 16, y + 16, x + 56, y + 56, vif) > 100
                and compter(p, x - 20, y + 76, x + 92, y + 98, lambda c: min(c) > 120) > 40 for x in XS) for y in YS]


heure, h2 = (compter(p, 31, 22, 392, 96, blanc) for p in (nu, retour))
voir(heure > 5000 and h2 > 5000, "la grande horloge blanche, en haut a gauche (%d points)" % heure)
voir(not pareil(nu, retour, 31, 22, 392, 96), "elle a avance pendant l'essai")
voir(compter(nu, 760, 24, 893, 46, blanc) > 60 and compter(nu, 740, 50, 893, 78, vif) > 200, "\"$ date\" en blanc, et la date en orange, en haut a droite")
voir(nu(5, 700)[0] < 16 and nu(512, 292)[0] > nu(5, 700)[0] + 8 and compter(nu, 0, 500, 940, 620, lambda c: max(c) < 60) == 940 * 120,
     "le fond est presque noir, plus chaud au centre")
voir(vif(tuple(2 * v for v in nu(461, 159))) and nu(200, 159)[0] < 40, "la ligne orange, sous l'horloge")
voir(tuiles(nu) == [4, 4], "8 tuiles, chacune avec son dessin orange et son nom %s" % tuiles(nu))
bouge = [(x, y) for y in range(100, 630) for x in range(34, 700) if nu(x, y) != script(x, y)]
voir(len(bouge) > 100 and all(max(script(*q)) < 70 for q in bouge) and tuiles(script) == [4, 4]
     and all(pareil(nu, script, x, y, x + 72, y + 72) for x in XS for y in YS),
     "le script s'ecrit derriere, tres pale, sans toucher aux tuiles (%d points de plus en 10 s)" % len(bouge))
voir(nu(60, CHERCHER) == (0x26, 0x26, 0x26) and nu(845, CHERCHER + 27) == SOMBRE and compter(nu, 50, 685, 72, 718, vif) > 50,
     "la barre \"chercher\", son $ orange et son bouton")
voir(deux(XS[0] + 36, YS[0] + 22) == (0x28, 0xc8, 0x78) and deux(XS[1] + 10, YS[0] + 36) == TUILE
     and compter(deux, XS[1] + 16, YS[0] + 16, XS[1] + 56, YS[0] + 56, vif) < 20 and deux(XS[2] + 10, YS[0] + 36) != TUILE and tuiles(deux) == [0, 0],
     "bureau.conf change : 2 tuiles, l'application absente est pale")
voir(nu(XS[0] + 10, 400 + 36) == TUILE and compter(nu, XS[0] + 16, 416, XS[0] + 56, 456, vif) > 100,
     "la 9e tuile, Capture, commence la 3e rangee, avec son dessin orange")
# le message : 318 x 72, a (622, 590), entre les tuiles et la barre ; son bord orange, son dessin au trait, ses lettres
ORANGE = (0xff, 0x6a, 0)
voir(all(capture(x, y) == ORANGE for x, y in ((623, 626), (939, 600), (780, 590), (780, 661))) and capture(930, 600) == (0x13, 0x14, 0x18)
     and compter(capture, 638, 606, 678, 650, vif) > 60 and compter(capture, 692, 600, 930, 622, blanc) > 60
     and all(nu(x, y) != ORANGE for x, y in ((623, 626), (780, 590))),
     "Impr. ecran du cote Linux : le message se montre de ce cote-ci, avec son dessin au trait (%d points)" % compter(capture, 638, 606, 678, 650, vif))
bord = [p(XS[2] + 36, YS[0]) for p in (nu, survol)]
voir(tuiles(survol) == [4, 4] and bord[1] == (0x9a, 0x4a, 0x1e) != bord[0] and survol(XS[3] + 36, YS[0]) == bord[0],
     "bureau.conf remis : 8 tuiles ; celle sous la souris s'eclaire, elle seule")


def lignes(p):
    """La liste au-dessus de la barre : la ligne allumee, puis les autres (32 points chacune)."""
    y, n = CHERCHER - 8 - 4, 0
    while y > 100 and p(60, y) in (TUILE, SOMBRE):
        n += 1
        y -= 32
    return n, p(60, y + 32) == SOMBRE if n else False


voir(ouvert(60, CHERCHER) == VIF and lignes(ouvert) == (9, True), "un clic dans la barre : elle s'allume, et 9 applications se montrent %s" % (lignes(ouvert),))
voir(lignes(cherche) == (1, True) and compter(cherche, 80, 685, 130, 718, blanc) > 60, "\"hor\" est ecrit dans la barre, et il ne reste que l'horloge %s" % (lignes(cherche),))
voir(lignes(echap)[0] == 0 and all(pareil(echap, nu, a, CHERCHER, b, CHERCHER + 54) for a, b in ((32, 116), (730, 890)))       # le milieu : l'editeur, la souris
     and pareil(echap, nu, 116, CHERCHER + 12, 294, CHERCHER + 54), "Echap : la barre et la liste se ferment")
voir(lignes(dehors)[0] == 0 and dehors(60, CHERCHER) != VIF, "un clic a cote aussi")
voir(lignes(question) == (1, True) and compter(question, 70, 638, 300, 662, lambda c: min(c) > 160) > 200, "Eteindre demande de recliquer")
voir(compter(wine, 31, 674, 892, 728, lambda c: c == TUILE or c == SOMBRE) < 50 and wine(400, 30) != nu(400, 30) and compter(wine, 0, 450, 944, 700, lambda c: c[0] > 150) > 2000,
     "Ctrl+Alt+L : rien du bureau Linux du cote Wine")
voir(retour(60, CHERCHER) == (0x26, 0x26, 0x26) and compter(retour, 740, 50, 893, 78, vif) > 200, "et il revient au retour")
voir(compter(nu, 855, 89, 892, 126, vif) > 60, "en haut a droite, le bouton d'arret")


def pastilles(p):
    """Les pastilles du bas : (orange, grises), en points."""
    return tuple(compter(p, 380, 740, 540, 752, f) for f in (lambda c: c == VIF, lambda c: c == (0x3a, 0x3a, 0x3a)))


def bas(p):                                 # les tuiles des deux rangees du bas, que les fenetres ne couvrent pas
    return sum(p(x + 10, y + 36) == TUILE and compter(p, x + 16, y + 16, x + 56, y + 56, vif) > 60 for x in XS[3:] for y in (400, 511))


p0, p1, p2, p3 = (pastilles(p) for p in (nu, pages, page2, page1))
voir(p0[0] > 300 and p0[1] == 0 and p1[0] > 300 and p1[1] > 60 and bas(pages) == 2, "20 tuiles : deux pages, et leurs pastilles %s" % (p1,))
voir(bas(page2) == 0 and p2[0] > 300 and not pareil(page2, pages, 380, 740, 540, 752) and pareil(page2, page2b, 380, 740, 540, 752) and bas(page2b) == 0, "la roulette montre la 2e page, et s'y arrete")
voir(bas(page1) == 2 and pareil(page1, pages, 380, 740, 540, 752), "sa pastille ramene la 1re")
voir([arret(670, y) for y in (141, 173)] == [SOMBRE, TUILE] and arret(873, 88) == VIF and arret2(670, 141) != SOMBRE and arret2(873, 88) == (0x26, 0x26, 0x26),
     "le bouton d'arret ouvre son menu (Eteindre, Redemarrer) ; Echap le ferme")


def passage(p):
    """La fenetre du passage, 380 x 104 au milieu : son bord orange, et combien sa barre est pleine."""
    bord = all(p(x, y) == (0xff, 0x6a, 0) for x, y in ((512, 332), (400, 437), (322, 380), (703, 400)))
    return compter(p, 347, 409, 679, 411, lambda c: c == (0xff, 0x6a, 0)) // 2 if bord else None


a, b, c = passage(vers_wine), passage(vers_linux), passage(fini)
voir(a is not None and 60 < a < 332, "en changeant de monde, une petite fenetre, avec sa barre qui se remplit (%s points sur 332)" % a)
voir(b is not None and 60 < b < 332 and compter(vers_linux, 31, 22, 392, 96, blanc) > 5000, "elle ne bloque pas : on est deja revenu cote Linux pendant qu'elle se montre")
voir(c is None and pareil(fini, retour, 740, 170, 940, 560), "puis elle s'en va toute seule")
sys.exit(1 if echecs else 0)
