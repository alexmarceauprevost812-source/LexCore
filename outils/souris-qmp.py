#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - bouge la souris de QEMU (QMP) et cherche le pointeur sur les photos (test-souris.sh).
# Usage : outils/souris-qmp.py absolue|ps2 <port QMP>
import json
import os
import socket
import subprocess
import sys
import time

mode, port = sys.argv[1], int(sys.argv[2])
JOURNAL = "build/test-souris-%s.txt" % mode
L, H = 1024, 768
echecs = 0


def connecter():
    for _ in range(100):
        try:
            return socket.create_connection(("127.0.0.1", port))
        except OSError:
            time.sleep(0.1)
    sys.exit("  [ECHEC] %s : QEMU ne repond pas" % mode)


f = connecter().makefile("rw")
f.readline()


def qmp(ordre, **args):
    f.write(json.dumps({"execute": ordre, "arguments": args}) + "\n")
    f.flush()
    while True:
        r = json.loads(f.readline())
        if "error" in r:
            sys.exit("  [ECHEC] %s : %s : %s" % (mode, ordre, r["error"]["desc"]))
        if "return" in r:
            return


def gestes(*ev):
    qmp("input-send-event", events=list(ev))
    time.sleep(0.1)


def aller(x, y):                                  # la fenetre : une position, de 0 a 32767
    gestes(*({"type": "abs", "data": {"axis": a, "value": (v * 32768 + 16384) // n}} for a, v, n in (("x", x, L), ("y", y, H))))


def pas(dx, dy):                                  # une souris PS/2 : des petits pas
    while dx or dy:
        sx, sy = max(-50, min(50, dx)), max(-50, min(50, dy))
        gestes({"type": "rel", "data": {"axis": "x", "value": sx}}, {"type": "rel", "data": {"axis": "y", "value": sy}})
        dx, dy = dx - sx, dy - sy


def clic():
    for bas in (True, False):
        gestes({"type": "btn", "data": {"button": "left", "down": bas}})


def photo(nom):
    time.sleep(1.5)
    chemin = os.path.abspath("build/souris-%s-%s.ppm" % (mode, nom))
    qmp("screendump", filename=chemin)
    d = open(chemin, "rb").read()
    return chemin, d[len(d) - L * H * 3:]


def change(a, b, x0, y0, x1, y1):                 # les points differents dans ce rectangle
    return [(x, y) for y in range(max(0, y0), min(H, y1)) for x in range(max(0, x0), min(L, x1))
            if a[(y * L + x) * 3:(y * L + x) * 3 + 3] != b[(y * L + x) * 3:(y * L + x) * 3 + 3]]


def dire(bon, quoi):
    global echecs
    echecs += not bon
    print("  [%s] %s : %s" % ("ok" if bon else "ECHEC", mode, quoi))


def pointeur(avant, apres, x, y, quoi):           # la fleche commence a (x - 1, y - 1) : son contour
    p = change(avant, apres, x - 60, y - 60, x + 60, y + 60)
    ou = (min(a for a, _ in p), min(b for _, b in p)) if p else None
    dire(ou == (x - 1, y - 1), "%s (voulu %d, %d ; vu %s)" % (quoi, x, y, ou))


qmp("qmp_capabilities")
limite = time.time() + 240
while time.time() < limite:                       # le bureau, une fois le logo parti
    chemin, _ = photo("depart")
    if subprocess.run([sys.executable, "outils/photo-iso.py", "bureau", chemin], capture_output=True).returncode == 0:
        break
else:
    sys.exit("  [ECHEC] %s : le bureau n'est jamais venu (%s)" % (mode, JOURNAL))
time.sleep(5)

# a droite du script qui s'ecrit (lexos-ecran), et sous les tuiles : rien d'autre n'y bouge
if mode == "absolue":
    aller(880, 590)
    _, a = photo("1")
    aller(780, 450)
    _, b = photo("2")
    pointeur(a, b, 780, 450, "le pointeur va ou est celui de la fenetre, sans clic")
    aller(880, 560)
    _, a = photo("3")
    pointeur(b, a, 880, 560, "et il la suit")
    pas(-120, -90)
    _, b = photo("4")
    pointeur(a, b, 760, 470, "les petits pas PS/2 marchent encore, sans derive")
    pas(-460, 231)                                # jusqu'a "chercher" : le clic ne doit pas ramener a l'ancienne position
else:
    pas(-1500, -1500)                             # le coin, pour savoir d'ou on part
    pas(880, 590)
    _, a = photo("1")
    pas(-100, -140)
    _, b = photo("2")
    pointeur(a, b, 780, 450, "sans vmmouse (un vrai PC), les petits pas marchent")
    pas(-480, 251)
_, a = photo("5")
clic()
_, b = photo("6")
menu = len(change(a, b, 60, 380, 470, 660))       # la liste de lexos-ecran s'ouvre au-dessus de "chercher"
dire(menu > 5000, "un clic sur \"chercher\" ouvre la liste (%d points changes)" % menu)
texte = open(JOURNAL, encoding="utf-8", errors="replace").read()
allumee = "[souris] la fenetre donne la position exacte" in texte
dire(allumee == (mode == "absolue"), "vmmouse %s" % ("allumee par Xorg" if allumee else "absente"))
dire("PANIQUE" not in texte, "aucune panique")
sys.exit(1 if echecs else 0)
