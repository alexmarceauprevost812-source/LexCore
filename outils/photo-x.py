#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos du serveur X et du bureau de LexOS (QEMU screendump, PPM).
# Usage : outils/photo-x.py <depart> <souris> <deplace> <texte> <ferme> <agrandi>
#                            <reduit> <revenu> <menu> <terminal> <tire> <question>
#                            <wine> <linux> <wine2> <bouton> <nu> <nu-wine> <menu-wine> <favoris> <horloge> <refermee>
#                            <vie-menu> <vie-ouvert> <vie-autre> <bord-01> ... <bord-12>
#   depart  : le bureau de lexos-ecran couvre l'ecran ; les deux xterm sont la (A en
#             +100+80, B en +560+80), chacun avec sa barre de titre : bleue pour celle
#             qui a le clavier (la derniere ouverte), grise pour l'autre ;
#   souris  : le pointeur a quitte le centre ;
#   deplace : la souris a tire la barre de titre de A : A est en +160+120 (bleue, elle a
#             le clavier), et le fond est revenu la ou etait sa barre ;
#   texte   : une ligne tapee au clavier est dessinee dans B, cliquee avant (plus de
#             pixels sombres dans ses lignes de texte qu'avant) ;
#   ferme   : le bouton Fermer de B : le fond est revenu a sa place ;
#   agrandi : le bouton Agrandir de A : sa barre de titre est en haut de l'ecran, et
#             la fenetre couvre l'ecran, sauf le dock ;
#   reduit  : A est cachee (le fond), sa tuile est dans le dock, pale ;
#   revenu  : un clic sur cette tuile a ramene A a sa place, avec le clavier ;
#   menu    : le nom de l'application sous la souris, a cote du dock ;
#   terminal: un xterm de plus, avec le clavier ; deux tuiles de fenetre dans le dock ;
#   tire    : le coin et le bord gauche tires : A a grandi, de (132,96) a (560,400), et le
#             programme remplit toute la place ;
#   question: "Eteindre ? Reclique" est ecrit dans le menu, sur la ligne allumee ;
#   wine    : le cote Wine : l'image LexOS Pro, sa seule fenetre avec le clavier, un seul
#             bouton de fenetre, et une seule horloge ;
#   linux   : Ctrl+Alt+L : tout le cote Linux est revenu, comme avant ;
#   wine2   : Ctrl+Alt+L encore : le cote Wine, comme avant ;
#   bouton  : Ctrl+Alt+W ramene aussi du cote Linux ;
#   menu-wine : le L du centre a ouvert le menu, avec ses icones ;
#   favoris : au bord droit, les cinq ronds sont sortis, et un nom est ecrit a cote ;
#   horloge : l'horloge a aiguilles est ouverte, et montre l'heure et le jour de la photo ;
#   refermee: un 2e clic l'a fermee ;
#   vie-*   : l'icone Fichiers s'ouvre sous la souris, comme dans bureau/icones/fichiers-anime.pam
#             (dans le menu, puis dans les favoris) ; sur Terminal, elle s'est refermee ;
#   bord-*  : la souris collee au bord droit : les favoris restent sortis.
import math
import os
import sys
import time

echecs = 0


def voir(ok, quoi):
    global echecs
    print("  [%s] %s" % ("ok" if ok else "ECHEC", quoi))
    if not ok:
        echecs += 1


def lire(chemin):
    with open(chemin, "rb") as f:
        donnees = f.read()
    champs, pos = [], 0
    while len(champs) < 4:                      # P6, largeur, hauteur, maximum
        while donnees[pos:pos + 1].isspace():
            pos += 1
        debut = pos
        while not donnees[pos:pos + 1].isspace():
            pos += 1
        champs.append(donnees[debut:pos])
    largeur, hauteur = int(champs[1]), int(champs[2])
    pixels = donnees[pos + 1:]

    def rvb(x, y):
        i = (y * largeur + x) * 3
        return tuple(pixels[i:i + 3])
    return largeur, hauteur, rvb


def fond(rvb, h, x0, y0, x1, y1, cote=None):
    """Le fond d'ecran de LexOS, point pour point : le meme que sur la photo du bureau nu, de ce cote."""
    nu = cote or LINUX
    return all(rvb(x, y) == nu(x, y) for y in range(y0, y1) for x in range(x0, x1))


def sombres(rvb, x0, y0, x1, y1):
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if sum(rvb(x, y)) < 300)


ACTIF, INACTIF = (0xb8, 0x4a, 0x00), (0x3a, 0x3d, 0x44)   # bureau/fenetres.c


def barre_titre(rvb, x, y, couleur):
    """La barre de titre (24 lignes) d'une fenetre dont le cadre commence en (x, y) : de
    la couleur donnee sur au moins 85 % (le titre y est ecrit, en blanc)."""
    n = sum(1 for yy in range(y + 2, y + 22) for xx in range(x + 30, x + 300) if rvb(xx, yy) == couleur)
    return n > 0.85 * 20 * 270


# bureau/barre.c (cote Wine) : le fond, un bouton, celui de la fenetre qui a le clavier, une reduite
B_FOND, B_NORMAL, B_ACTIF, B_REDUIT = (0x0c, 0x0d, 0x0f), (0x26, 0x28, 0x2d), (0xb8, 0x4a, 0x00), (0x17, 0x18, 0x1b)


def dock(rvb):
    """Ce que dit le dock de chaque fenetre du cote Linux (bureau/dock-linux.c), sous ses 4 applications :
    "active" (contour orange), "reduite" (icone pale) ou "la"."""
    haut = [y for y in range(0, 384) if rvb(984, y) == (0x2c, 0x2c, 0x2c)]
    if not haut:
        return None
    n = (768 - 2 * haut[0] - 32) // 60
    vus = []
    for i in range(4, n):
        y = haut[0] + 16 + 60 * i + 30                          # le centre de la tuile
        eclat = max(rvb(a, b)[0] for a in range(972, 997) for b in range(y - 12, y + 13))
        vus.append("active" if rvb(984, y - 25) == (0xff, 0x6a, 0x1a) else "reduite" if eclat < 150 else "la")
    return vus


def sans_barre(rvb):
    """Du cote Linux, rien n'est plus reserve en bas : pas de lisere orange d'un bord a l'autre."""
    return sum(rvb(x, 728) == (0xff, 0x6a, 0x00) for x in range(1024)) < 10


def boutons(rvb):
    """La couleur de chaque bouton de fenetre de la barre : une bande unie d'au moins 20 points,
    entre Demarrer et le bouton du cote, au-dessus du texte."""
    vus, debut = [], 160
    for x in range(161, 891):
        if rvb(x, 736) != rvb(debut, 736):
            if x - debut >= 20 and rvb(debut, 736) in (B_NORMAL, B_ACTIF, B_REDUIT):
                vus.append(rvb(debut, 736))
            debut = x
    return vus


try:
    l, h, depart = lire(sys.argv[1])
    souris, deplace, texte, ferme, agrandi, reduit, revenu, menu, terminal, tire, question, wine, linux, wine2, bouton = (
        lire(c)[2] for c in sys.argv[2:17])
    LINUX, WINE = (lire(c)[2] for c in sys.argv[17:19])        # le bureau nu, de chaque cote
    menu_wine, favoris, horloge, refermee = (lire(c)[2] for c in sys.argv[19:23])
    vie_menu, vie_ouvert, vie_autre = (lire(c)[2] for c in sys.argv[23:26])
    bords = [lire(c)[2] for c in sys.argv[26:]]
    assert len(bords) == 12
    with open("bureau/icones/fichiers-anime.pam", "rb") as f:
        BANDE = f.read()
except (OSError, IndexError, ValueError, AssertionError) as e:
    print("  [ECHEC] les photos du serveur X manquent (%s)" % e)
    sys.exit(1)

sombre = sum(1 for y in range(400, 630, 3) for x in range(0, 944, 3) if max(LINUX(x, y)) < 60)
voir(sombre > 0.99 * 77 * 315 and fond(depart, h, 20, 600, 300, 725),
     "le fond du cote Linux, presque noir")
# bureau/fonds/lexos-pro.png, 1024 x 575 points, posee sur la barre : "Lex" en blanc, "OS Pro" en orange
lex = sum(1 for y in range(325, 425) for x in range(400, 612) if min(WINE(x, y)) > 190)
pro = sum(1 for y in range(325, 425) for x in range(612, 985) if WINE(x, y)[0] > 200 and WINE(x, y)[2] < 90)
voir(lex > 5000 and pro > 10000 and max(max(WINE(x, y)) for y in range(0, 140, 5) for x in range(340, 1024, 5)) < 12,      # a gauche : les icones du bureau
     "le fond du cote Wine : l'image LexOS Pro, en entier, et le noir au-dessus (%d points blancs, %d oranges)" % (lex, pro))
voir(sum(1 for y in range(22, 96) for x in range(31, 392) if min(depart(x, y)) > 200) > 5000, "la grande horloge est en haut a gauche")
blancs = sum(1 for y in range(180, 270) for x in range(104, 454) if min(depart(x, y)) > 200)
voir(blancs > 0.90 * 90 * 350, "la fenetre de xterm A est ouverte (blanche, en +100+80)")
gris = sum(1 for y in range(120, 220) for x in range(102, 450)
           if 60 < min(depart(x, y)) and max(depart(x, y)) < 200 and max(depart(x, y)) - min(depart(x, y)) < 6)
voir(gris > 300, "xterm ecrit en DejaVu lisse : %d points gris au bord des lettres (aucun avec une police bitmap)" % gris)
actives = [barre_titre(depart, x, 56, ACTIF) for x in (96, 556)]
inactives = [barre_titre(depart, x, 56, INACTIF) for x in (96, 556)]
voir(all(a or i for a, i in zip(actives, inactives)) and actives.count(True) == 1,
     "lexos-fenetres : les deux fenetres ont leur barre de titre, une seule a le clavier (la derniere ouverte)")
voir(sorted(dock(depart)) == ["active", "la"] and sans_barre(depart), "le dock a une tuile par fenetre, une seule allumee %s ; plus de barre en bas" % dock(depart))
cx, cy = l // 2, h // 2
centre = [(x, y) for y in range(cy - 2, cy + 20) for x in range(cx - 2, cx + 14)]
voir(sum(1 for p in centre if depart(*p) != souris(*p)) > 20, "la souris a bouge : le pointeur a quitte le centre")
voir(barre_titre(deplace, 156, 96, ACTIF) and fond(deplace, h, 97, 100, 154, 300),
     "tiree par sa barre de titre, la fenetre A a suivi la souris (+100+80 -> +160+120) et pris le clavier")
avant, apres = sombres(deplace, 562, 82, 914, 300), sombres(texte, 562, 82, 914, 300)
voir(apres > avant + 150, "la ligne tapee au clavier est dessinee dans B, cliquee (%d -> %d pixels sombres)" % (avant, apres))
voir(fond(ferme, h, 600, 100, 900, 270), "le bouton Fermer : la fenetre B est partie")
blancs = sum(1 for y in range(300, 700) for x in range(100, 900) if min(agrandi(x, y)) > 200)
voir(barre_titre(agrandi, 0, 0, ACTIF) and blancs > 0.98 * 400 * 800,
     "le bouton Agrandir : la fenetre A couvre l'ecran")
voir(dock(agrandi) == ["active"] and agrandi(500, h - 1) == ACTIF and min(agrandi(500, h - 6)) > 200 and agrandi(943, 400) == ACTIF and agrandi(946, 400) != ACTIF,
     "la fenetre agrandie va jusqu'en bas de l'ecran, et s'arrete au dock, qui reste visible")
voir(dock(ferme) == ["active"], "la fenetre fermee n'a plus de tuile dans le dock")
coins = [tire(132, 250), tire(135, 250), tire(556, 250), tire(559, 250), tire(300, 396), tire(300, 399)]
dehors = fond(tire, h, 120, 100, 132, 398) and fond(tire, h, 560, 100, 640, 300) and fond(tire, h, 140, 400, 380, 440)
blancs = sum(1 for y in range(250, 390) for x in range(140, 550) if min(tire(x, y)) > 200)
voir(coins == [ACTIF] * 6 and dehors, "tiree par son coin, puis par son bord gauche, A va de (132,96) a (560,400), pas plus loin")
voir(blancs > 0.95 * 140 * 410, "et xterm remplit sa nouvelle place")
voir(fond(reduit, h, 165, 100, 460, 315) and dock(reduit) == ["reduite"],
     "le bouton Reduire : A est cachee, sa tuile reste dans le dock, pale")
voir(barre_titre(revenu, 132, 96, ACTIF) and dock(revenu) == ["active"],
     "un clic dans le dock : A est revenue a sa place, avec le clavier")
bulle = [x for x in range(700, 940) if menu(x, 264) == (0x14, 0x14, 0x14)]
clairs = sum(1 for y in range(252, 278) for x in range(840, 940) if min(menu(x, y)) > 200)
voir(len(bulle) > 20 and clairs > 60, "la souris sur Terminal, dans le dock : son nom s'ecrit a cote, par-dessus A (%d points clairs)" % clairs)
voir(dock(terminal) == ["la", "active"], "Terminal : une fenetre de plus, sa tuile est dans le dock %s" % dock(terminal))
SOMBRE = (0x7a, 0x2a, 0x06)
ligne = [y for y in range(129, 261) if question(670, y) == SOMBRE]
clairs = sum(1 for y in ligne for x in range(676, 890) if min(question(x, y)) > 200)
voir(28 <= len(ligne) <= 34 and clairs > 100, "le bouton d'arret, puis Eteindre : il demande de recliquer (%d points de texte sur la ligne allumee)" % clairs)


def une_heure(rvb):
    """Du cote Wine, seule l'heure de lexos-horloge est dans la barre : plus de date a cote."""
    return (sum(1 for y in range(738, 760) for x in range(864, 950) if min(rvb(x, y)) > 200) < 5
            and sum(1 for y in range(738, 760) for x in range(950, 1012) if min(rvb(x, y)) > 200) > 60)


def cote_wine(rvb):
    return (fond(rvb, h, 0, 0, 290, 700, WINE) and fond(rvb, h, 700, 0, 950, 727, WINE)
            and barre_titre(rvb, 296, 176, ACTIF) and boutons(rvb) == [B_ACTIF] and une_heure(rvb))


def pareilles(a, b):
    """Le meme bureau, au texte des fenetres, a l'heure et a la tuile sous la souris pres :
    les memes bords, barres et boutons."""
    points = [(x, y) for y in range(0, 24) for x in range(0, 1024, 3)] + [(x, y) for y in [*range(100, 205, 3), *range(262, 700, 3)] for x in range(946, 1022)]
    return sum(1 for p in points if a(*p) != b(*p)) < 0.01 * len(points)


voir(cote_wine(wine), "un programme .exe s'ouvre du cote Wine : l'image LexOS Pro, une seule horloge, aucune fenetre de Linux")
voir(pareilles(linux, terminal) and dock(linux) == ["la", "active"] and sans_barre(linux),
     "Ctrl+Alt+L : le cote Linux est revenu, avec ses deux fenetres")
voir(cote_wine(wine2), "Ctrl+Alt+L encore : le cote Wine est revenu, avec le clavier")
voir(pareilles(bouton, terminal) and dock(bouton) == ["la", "active"], "Ctrl+Alt+W ramene aussi du cote Linux")
# bureau/menu.c : 540 x 446 en (242, 278) ; les icones, 5 par ligne de 100 points
couleurs = [len({menu_wine(x, y) for y in range(389, 429) for x in range(262 + 100 * k + 30, 262 + 100 * k + 70)}) for k in range(3)]
voir(menu_wine(250, 290) == B_FOND and menu_wine(775, 715) == B_FOND and min(couleurs[:1]) > 20,
     "le L du centre ouvre le menu du cote Wine, avec ses icones (%d couleurs dans la premiere)" % couleurs[0])
# bureau/favoris.c : des ronds de 54, tous les 66 (le premier est centre en y = 232), a 14 points du bord
cx = 1024 - 14 - 27


def sortis(rvb):
    """Les ronds 0, 1, 3 et 4 sont tout a fait sortis : leur bord gauche est a sa place."""
    return all(sum(rvb(x, 232 + 66 * k + dy)[0] > 200 for x in range(cx - 27, cx - 20) for dy in (-1, 0, 1)) >= 3 for k in (0, 1, 3, 4))


voir(all(map(sortis, bords)), "la souris collee au bord : les favoris sortent et restent sortis (%d photos sur 12)" % sum(map(sortis, bords)))
voir(sortis(favoris) and sum(1 for y in range(286, 316) for x in range(850, 940) if min(favoris(x, y)) > 200) > 40,
     "au bord droit, les favoris sortent, et le nom de celui qu'on vise est ecrit")
heure = [(x, y) for y in range(736, 762) for x in range(966, 1022)]
voir(sum(1 for p in heure if min(WINE(*p)) > 200) > 60 and any(WINE(*p) != wine2(*p) for p in heure),
     "l'heure est ecrite dans la barre du cote Wine, et elle avance")


def orange(c):
    return c[0] > 180 and c[0] > c[1] + 60 and c[2] < 90


# bureau/horloge.c : 300 de large en x = 652, posee 4 points au-dessus de la barre ; le cadran est
# centre en (150, 144). L'heure attendue est celle ou la photo a ete prise, au fuseau de LexOS.
os.environ["TZ"] = "EST5EDT,M3.2.0,M11.1.0"
time.tzset()
t = time.localtime(os.stat(sys.argv[21]).st_mtime)
premier = (t.tm_wday + 1 - t.tm_mday + 1 + 35) % 7                       # le 1er du mois ; 0 : dimanche
duree = (time.localtime(time.mktime((t.tm_year, t.tm_mon + 1, 1, 12, 0, 0, 0, 0, -1)) - 86400)).tm_mday
haut = 324 + 26 * (1 + (premier + duree + 6) // 7) + 10
cx, cy = 652 + 150, 768 - 40 - 4 - haut + 144


def aiguille(rvb, angle, r):
    a = math.radians(angle)
    return orange(rvb(round(cx + r * math.sin(a)), round(cy - r * math.cos(a))))


def montre(rvb):
    """Les minutes (de l'heure de la photo, a une pres) ou les deux aiguilles sont a leur place."""
    minutes = [(t.tm_hour * 60 + t.tm_min + k) % 1440 for k in (-1, 0, 1)]
    return [m for m in minutes if aiguille(rvb, m % 60 * 6 + t.tm_sec / 10, 102) and aiguille(rvb, m % 720 / 2, 66)]


def cadran(rvb):
    """L'anneau orange du cadran, a 124 points du centre : combien de points sur 72."""
    return sum(aiguille(rvb, 5 * k, 124.5) for k in range(72))


case = premier + t.tm_mday - 1
jour = (round(652 + 15 + 270 / 7 * (case % 7 + 0.5)), round(cy - 144 + 324 + 26 * (case // 7 + 1.5)))
rond = sum(orange(horloge(jour[0] + x, jour[1] + y)) for x, y in ((-10, 0), (10, 0), (0, -10), (0, 10)))
voir(cadran(horloge) > 65 and montre(horloge),
     "un clic sur l'heure ouvre l'horloge, et ses aiguilles montrent l'heure (%02d:%02d ; anneau %d sur 72)" % (t.tm_hour, t.tm_min, cadran(horloge)))
voir(rond == 4, "son calendrier a le bon jour dans le rond orange (le %d)" % t.tm_mday)
voir(cadran(refermee) < 20 and une_heure(refermee), "un autre clic la referme")
voir(cadran(bouton) < 20 and not une_heure(bouton), "ouverte, elle s'en va avec le cote Wine (anneau %d sur 72)" % cadran(bouton))


# bureau/vie.h : les 16 images de l'icone Fichiers, reduites comme lire_bande() (bureau/dessin.h)
bande = BANDE[BANDE.index(b"ENDHDR\n") + 7:]


def reduire(k, c):
    """L'image k de la bande, en c x c points : {(x, y): (r, v, b)} pour ses points tout a fait opaques."""
    vus = {}
    for y in range(c):
        for x in range(c):
            pts = [bande[((j * 16 + k) * 80 + i) * 4:][:4] for j in range(y * 80 // c, (y + 1) * 80 // c) for i in range(x * 80 // c, (x + 1) * 80 // c)]
            if all(p[3] == 255 for p in pts):
                vus[x, y] = tuple(sum(p[n] for p in pts) // len(pts) for n in range(3))
    return vus


def image_vue(rvb, x0, y0, c, souris):
    """Les images de la bande (0 : fermee, 15 : ouverte) qu'on voit en (x0, y0), point pour point, loin du pointeur."""
    def pareille(k):
        points = [(x0 + x, y0 + y, v) for (x, y), v in reduire(k, c).items()
                  if not (-6 < x0 + x - souris[0] < 24 and -6 < y0 + y - souris[1] < 28)]
        return len(points) > 300 and all(max(abs(a - b) for a, b in zip(rvb(x, y), v)) <= 1 for x, y, v in points)
    return [k for k in range(16) if pareille(k)]


# le menu : Fichiers est la 2e case ; les favoris : le 2e rond, son icone a 38 points
m0, m1 = (image_vue(p, 392, 389, 40, s) for p, s in ((menu_wine, (380, 748)), (vie_menu, (370, 440))))
autres = [(262 + 100 * k + 30 + x, 389 + y) for k in (0, 2, 3, 4) for x in range(40) for y in range(-4, 40)]
voir(m0 == [0] and m1 == [15] and all(menu_wine(*p) == vie_menu(*p) for p in autres),
     "dans le menu, l'icone Fichiers s'ouvre sous la souris (image %s, puis %s sur 15), et elle seule" % (m0, m1))
f0, f1, f2 = (image_vue(p, 964, 279, 38, s) for p, s in ((favoris, (965, 312)), (vie_ouvert, (965, 312)), (vie_autre, (965, 246))))
voir(f0 and 0 < min(f0) and max(f0) < 15, "dans les favoris, elle est prise en train de s'ouvrir (image %s sur 15)" % f0)
voir(f1 == [15] and f2 == [0], "puis elle est ouverte (%s), et la souris partie, elle s'est refermee (%s)" % (f1, f2))
boite = [(x, y) for y in range(220, 238) for x in range(968, 999)]
levee, sur_place = (sum(vie_autre(x, y - n) == favoris(x, y) for x, y in boite) / len(boite) for n in (4, 0))
lentille = sum(min(vie_autre(x, y)[:2]) > 180 for y in (249, 250) for x in range(984, 990))
voir(levee > 0.97 > sur_place and lentille > 9,
     "une icone sans bande (Terminal) est soulevee par la projection (%d %% de ses points 4 plus haut, lentille %d sur 12)" % (100 * levee, lentille))
sys.exit(1 if echecs else 0)
