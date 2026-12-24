#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - verifie les photos du serveur X et du bureau de LexOS (QEMU screendump, PPM).
# Usage : outils/photo-x.py <depart> <souris> <deplace> <texte> <ferme> <agrandi>
#                            <reduit> <revenu> <menu> <terminal> <tire> <question>
#                            <wine> <linux> <wine2> <bouton>
#   depart  : le degrade de lexos-fond couvre l'ecran ; les deux xterm sont la (A en
#             +100+80, B en +560+80), chacun avec sa barre de titre : bleue pour celle
#             qui a le clavier (la derniere ouverte), grise pour l'autre ;
#   souris  : le pointeur a quitte le centre ;
#   deplace : la souris a tire la barre de titre de A : A est en +160+120 (bleue, elle a
#             le clavier), et le fond est revenu la ou etait sa barre ;
#   texte   : une ligne tapee au clavier est dessinee dans B, cliquee avant (plus de
#             pixels sombres dans ses lignes de texte qu'avant) ;
#   ferme   : le bouton Fermer de B : le fond est revenu a sa place ;
#   agrandi : le bouton Agrandir de A : sa barre de titre est en haut de l'ecran, et
#             la fenetre couvre l'ecran, sauf la barre des taches ;
#   reduit  : A est cachee (le fond), son bouton est dans la barre, eteint ;
#   revenu  : un clic sur ce bouton a ramene A a sa place, avec le clavier ;
#   menu    : le menu LexOS est ouvert, par-dessus A agrandie ;
#   terminal: un xterm de plus, avec le clavier ; deux boutons dans la barre ; l'heure
#             a avance depuis le depart ;
#   tire    : le coin et le bord gauche tires : A a grandi, de (132,96) a (560,400), et le
#             programme remplit toute la place ;
#   question: "Eteindre ? Reclique" est ecrit dans le menu, sur la ligne allumee ;
#   wine    : le cote Wine : son fond lie de vin, sa seule fenetre avec le clavier, un seul
#             bouton de fenetre, et "Wine" sur le bouton du cote ;
#   linux   : Ctrl+Alt+L : tout le cote Linux est revenu, comme avant ;
#   wine2   : Ctrl+Alt+L encore : le cote Wine, comme avant ;
#   bouton  : le bouton du cote ramene aussi du cote Linux.
import sys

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


# bureau/barre.c : le fond, un bouton, celui de la fenetre qui a le clavier, une reduite
B_FOND, B_NORMAL, B_ACTIF, B_REDUIT = (0x0c, 0x0d, 0x0f), (0x26, 0x28, 0x2d), (0xb8, 0x4a, 0x00), (0x17, 0x18, 0x1b)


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
except (OSError, IndexError, ValueError) as e:
    print("  [ECHEC] les photos du serveur X manquent (%s)" % e)
    sys.exit(1)

courbes = [sum(1 for y in range(400, 700) for x in range(0, 944) if p(x, y)[0] > 150 and p(x, y)[0] > p(x, y)[1] + 50) for p in (LINUX, WINE)]
rose = sum(1 for y in range(400, 700) for x in range(0, 944) if WINE(x, y)[0] > 150 and WINE(x, y)[2] > WINE(x, y)[1])
voir(min(courbes) > 2500 and rose > 2000 and fond(depart, h, 20, 650, 300, 725),
     "le fond de LexOS : la courbe orange du cote Linux, rose du cote Wine (%d et %d points)" % tuple(courbes))
voir(sum(1 for y in range(18, 48) for x in range(74, 190) if min(depart(x, y)) > 200) > 500, "\"LexOS\" est ecrit en haut a gauche")
blancs = sum(1 for y in range(180, 270) for x in range(104, 454) if min(depart(x, y)) > 200)
voir(blancs > 0.90 * 90 * 350, "la fenetre de xterm A est ouverte (blanche, en +100+80)")
gris = sum(1 for y in range(120, 220) for x in range(102, 450)
           if 60 < min(depart(x, y)) and max(depart(x, y)) < 200 and max(depart(x, y)) - min(depart(x, y)) < 6)
voir(gris > 300, "xterm ecrit en DejaVu lisse : %d points gris au bord des lettres (aucun avec une police bitmap)" % gris)
actives = [barre_titre(depart, x, 56, ACTIF) for x in (96, 556)]
inactives = [barre_titre(depart, x, 56, INACTIF) for x in (96, 556)]
voir(all(a or i for a, i in zip(actives, inactives)) and actives.count(True) == 1,
     "lexos-fenetres : les deux fenetres ont leur barre de titre, une seule a le clavier (la derniere ouverte)")
voir(sorted(boutons(depart)) == sorted([B_NORMAL, B_ACTIF]) and sum(1 for y in range(738, 760) for x in range(42, 122) if min(depart(x, y)) > 200) > 150,
     "la barre des taches : le bouton Demarrer et un bouton par fenetre, un seul allume")
cx, cy = l // 2, h // 2
centre = [(x, y) for y in range(cy - 2, cy + 20) for x in range(cx - 2, cx + 14)]
voir(sum(1 for p in centre if depart(*p) != souris(*p)) > 20, "la souris a bouge : le pointeur a quitte le centre")
voir(barre_titre(deplace, 156, 96, ACTIF) and fond(deplace, h, 100, 60, 150, 92),
     "tiree par sa barre de titre, la fenetre A a suivi la souris (+100+80 -> +160+120) et pris le clavier")
avant, apres = sombres(deplace, 562, 82, 914, 300), sombres(texte, 562, 82, 914, 300)
voir(apres > avant + 150, "la ligne tapee au clavier est dessinee dans B, cliquee (%d -> %d pixels sombres)" % (avant, apres))
voir(fond(ferme, h, 600, 100, 900, 270), "le bouton Fermer : la fenetre B est partie")
blancs = sum(1 for y in range(300, 700) for x in range(100, 900) if min(agrandi(x, y)) > 200)
voir(barre_titre(agrandi, 0, 0, ACTIF) and blancs > 0.98 * 400 * 800,
     "le bouton Agrandir : la fenetre A couvre l'ecran")
voir(boutons(agrandi) == [B_ACTIF] and agrandi(500, h - 41) == ACTIF and min(agrandi(500, h - 46)) > 200,
     "la fenetre agrandie s'arrete juste au-dessus de la barre des taches, qui reste visible")
voir(boutons(ferme) == [B_ACTIF], "la fenetre fermee n'a plus de bouton dans la barre")
coins = [tire(132, 250), tire(135, 250), tire(556, 250), tire(559, 250), tire(300, 396), tire(300, 399)]
dehors = fond(tire, h, 120, 100, 132, 398) and fond(tire, h, 560, 100, 640, 300) and fond(tire, h, 140, 400, 380, 440)
blancs = sum(1 for y in range(250, 390) for x in range(140, 550) if min(tire(x, y)) > 200)
voir(coins == [ACTIF] * 6 and dehors, "tiree par son coin, puis par son bord gauche, A va de (132,96) a (560,400), pas plus loin")
voir(blancs > 0.95 * 140 * 410, "et xterm remplit sa nouvelle place")
voir(fond(reduit, h, 165, 100, 460, 315) and boutons(reduit) == [B_REDUIT],
     "le bouton Reduire : A est cachee, son bouton reste dans la barre")
voir(barre_titre(revenu, 132, 96, ACTIF) and boutons(revenu) == [B_ACTIF],
     "un clic dans la barre : A est revenue a sa place, avec le clavier")
clairs = sum(1 for y in range(698, 726) for x in range(16, 100) if min(menu(x, y)) > 200)
voir(menu(190, 702) == B_FOND and clairs > 60, "le bouton Demarrer ouvre le menu (Terminal en bas), par-dessus A")
voir(boutons(terminal) == [B_NORMAL, B_ACTIF], "Terminal : une fenetre de plus, son bouton est dans la barre")
ligne = [y for y in range(480, 727) if question(15, y) == B_ACTIF]
clairs = sum(1 for y in ligne for x in range(16, 190) if min(question(x, y)) > 200)
voir(20 <= len(ligne) <= 31 and clairs > 150, "Eteindre demande de recliquer (%d points de texte sur la ligne allumee)" % clairs)
C_WINE = (0x8c, 0x2f, 0x58)                             # le bouton du cote, cote Wine


def cote_wine(rvb):
    return (fond(rvb, h, 0, 0, 290, 700, WINE) and fond(rvb, h, 700, 0, 950, 727, WINE)
            and barre_titre(rvb, 296, 176, ACTIF) and boutons(rvb) == [B_ACTIF] and rvb(900, 736) == C_WINE)


def pareilles(a, b):
    """Le meme bureau, au texte des fenetres et a l'heure pres : les memes bords, barres et boutons."""
    points = [(x, y) for y in range(0, 24) for x in range(0, 1024, 3)] + [(x, y) for y in range(728, 768) for x in range(0, 950, 3)]
    return sum(1 for p in points if a(*p) != b(*p)) < 0.01 * len(points)


voir(cote_wine(wine), "un programme .exe s'ouvre du cote Wine : fond lie de vin, aucune fenetre de Linux")
voir(pareilles(linux, terminal) and boutons(linux) == [B_NORMAL, B_ACTIF] and linux(900, 736) == B_NORMAL,
     "Ctrl+Alt+L : le cote Linux est revenu, avec ses deux fenetres")
voir(cote_wine(wine2), "Ctrl+Alt+L encore : le cote Wine est revenu, avec le clavier")
voir(pareilles(bouton, terminal) and bouton(900, 736) == B_NORMAL, "le bouton du cote, dans la barre, ramene du cote Linux")
heure = [(x, y) for y in range(736, 762) for x in range(966, 1022)]
voir(sum(1 for p in heure if min(depart(*p)) > 200) > 60 and any(depart(*p) != terminal(*p) for p in heure),
     "l'heure est ecrite dans la barre, et elle avance")
sys.exit(1 if echecs else 0)
