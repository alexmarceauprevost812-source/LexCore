/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - Fichiers, du cote Linux (lexos-fichiers) : la page « Fichiers » de LexOS Pro, celle de
 * lexOS-2.0 (le bureau d'Alex, licence MIT), redessinee ici en C.
 *   - en haut : le dossier d'avant, le dossier parent, le chemin (on peut l'ecrire), chercher
 *     dans ce dossier, et la vue en liste ou en icones ;
 *   - les dossiers de tous les jours, l'ordinateur et la corbeille ;
 *   - en bas : ouvrir, nouveau dossier, renommer, copier, couper, coller, proprietes, corbeille.
 * Rien n'est efface pour de bon sans qu'on le demande : « supprimer » met a la corbeille
 * (~/.local/share/Trash, rangee comme sous les autres Linux), d'ou l'on peut restaurer. Un
 * fichier remplace y va aussi. Seul « Vider la corbeille » efface, apres une question.
 * Une icone dit le type du fichier : la couleur donne la famille, la bande son extension.
 * Une grosse copie se fait dans un processus a part : la fenetre continue de repondre.
 * Usage : lexos-fichiers [dossier | --corbeille] */
#define _GNU_SOURCE
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>
#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <stdarg.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <time.h>
#include "applis.h"

#define NOM        "Fichiers"
#define MARGE      16
#define H_BOUTON   32
#define H_LIGNE    28
#define L_CASE     108      /* la vue en icones */
#define H_CASE     92
#define GRANDE     48
#define PETITE     20
#define LONG       1024     /* un chemin */
#define CORBEILLE  "\1"     /* ce « dossier »-la n'est pas un chemin */

/* la palette de LexOS Pro */
#define FOND       "#090a0c"
#define PANNEAU    "#181b20"
#define HAUT       "#1f232a"
#define BORDURE    "#2a2f37"
#define ORANGE     "#ff7a18"
#define TEXTE      "#f2f0ec"
#define SECOND     "#a9b0ba"
#define FAIBLE     "#7c848f"
#define VERT       "#4ade80"
#define ROUGE      "#f87171"
#define JAUNE      "#fbbf24"
#define PAIRE      "#0e1013"

struct zone { int x, y, l, h; };
struct element {
    char nom[256];
    int dossier, lien, illisible;
    long long taille;
    time_t modifie;
    char origine[LONG];         /* dans la corbeille : d'ou il vient, et quand il a ete jete */
    char jete[24];
};

enum { A_RETOUR = 1, A_PARENT, A_VUE, A_OUVRIR, A_NOUVEAU, A_RENOMMER, A_COPIER, A_COUPER, A_COLLER, A_PROPRIETES,
       A_CORBEILLE, A_RESTAURER, A_VIDER, A_USUEL };
struct bouton { struct zone z; char nom[48]; int action, eteint, allume; char chemin[LONG]; };

static Display *d;
static int ecran, largeur = 880, hauteur = 600;
static Window fen;
static Pixmap image;
static XftDraw *dessin;
static GC gc, gc_icone;         /* gc_icone : jamais decoupe, pour fabriquer les icones */
static XftFont *f_titre, *f_texte, *f_gras, *f_petit, *f_bande[3];

static char ici[LONG], maison[LONG];
static char *histoire[64];
static int nb_histoire;
static struct element *elements;
static int nb_elements, *montres, nb_montres, choisi = -1, defile, en_icones, caches;
static time_t vu_le;                    /* la date du dossier quand on l'a lu */
static char cherche[64], chemin_tape[LONG];
static enum { RIEN, CHEMIN, CHERCHE } saisie;
static struct bouton boutons[32];
static int nb_boutons, survol = -1;
static struct zone z_chemin, z_cherche, z_liste;
static char etat[400];
static const char *teinte_etat = SECOND;
static char presse[LONG];               /* ce qu'on a copie ou coupe */
static int presse_coupe;
static pid_t travail;                   /* la copie en cours, dans son processus */
static int tube_travail = -1, travail_coupe;
static char travail_nom[LONG];
static Time dernier_clic;
static int dernier_choisi = -1, tire_barre = -1;

/* ---------- les petits outils ---------- */

static int dans(struct zone z, int x, int y) { return x >= z.x && x < z.x + z.l && y >= z.y && y < z.y + z.h; }
static int en_corbeille(void) { return !strcmp(ici, CORBEILLE); }

static void dire(const char *teinte, const char *format, ...) {
    va_list a;
    va_start(a, format);
    vsnprintf(etat, sizeof etat, format, a);
    va_end(a);
    teinte_etat = teinte;
}

static XftColor *encre(const char *nom) {
    static struct { const char *nom; XftColor c; } vues[24];
    static int nb;
    for (int i = 0; i < nb; i++) if (!strcmp(vues[i].nom, nom)) return &vues[i].c;
    if (nb == 24 || !XftColorAllocName(d, DefaultVisual(d, ecran), DefaultColormap(d, ecran), nom, &vues[nb].c)) return &vues[0].c;
    vues[nb].nom = nom;
    return &vues[nb++].c;
}

/* Le point d'une couleur, demande une seule fois au serveur */
static unsigned long pixel(const char *nom) {
    static struct { const char *nom; unsigned long p; } vues[32];
    static int nb;
    for (int i = 0; i < nb; i++) if (vues[i].nom == nom || !strcmp(vues[i].nom, nom)) return vues[i].p;
    unsigned long p = couleur(d, nom);
    if (nb < 32) { vues[nb].nom = nom; vues[nb++].p = p; }
    return p;
}

static unsigned rvb(const char *nom) { return (unsigned)strtoul(nom + 1, NULL, 16); }

static int mesurer(XftFont *f, const char *t) {
    XGlyphInfo m;
    XftTextExtentsUtf8(d, f, (const FcChar8 *)t, (int)strlen(t), &m);
    return m.xOff;
}

static int ecrire(XftFont *f, const char *teinte, int x, int milieu, const char *t) {
    XftDrawStringUtf8(dessin, encre(teinte), f, x, milieu + (f->ascent - f->descent) / 2, (const FcChar8 *)t, (int)strlen(t));
    return x + mesurer(f, t);
}

/* Le texte, raccourci avec « … » s'il depasse `place` points */
static const char *couper(XftFont *f, const char *t, int place) {
    static char s[LONG + 8];
    size_t n = strlen(t);
    if (n >= LONG) n = LONG - 1;
    memcpy(s, t, n);
    s[n] = 0;
    if (mesurer(f, s) <= place) return s;
    while (n > 0) {
        do n--; while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80);
        strcpy(s + n, "…");
        if (mesurer(f, s) <= place) break;
    }
    return s;
}

static void remplir(const char *teinte, int x, int y, int l, int h) {
    XSetForeground(d, gc, pixel(teinte));
    if (l > 0 && h > 0) XFillRectangle(d, image, gc, x, y, (unsigned)l, (unsigned)h);
}

/* Une boite aux coins ronds et lisses : les quatre coins sont calcules, le reste est rempli. */
static void boite(struct zone z, int r, const char *dehors, const char *contour, const char *dedans) {
    unsigned char points[16 * 16 * 3];
    struct toile t = { r, r, points };
    unsigned o = rvb(dehors), c = rvb(contour), i = rvb(dedans);
    if (z.l < 2 * r || z.h < 2 * r || r > 16) return;
    remplir(contour, z.x, z.y, z.l, z.h);
    remplir(dedans, z.x + 1, z.y + 1, z.l - 2, z.h - 2);
    for (int coin = 0; coin < 4; coin++) {
        for (int y = 0; y < r; y++)
            for (int x = 0; x < r; x++) {
                int gx = coin & 1 ? z.l - r + x : x, gy = coin & 2 ? z.h - r + y : y;
                unsigned char *p = points + (y * r + x) * 3;
                p[0] = (unsigned char)(o >> 16); p[1] = (unsigned char)(o >> 8); p[2] = (unsigned char)o;
                melanger(p, (int)(c >> 16 & 255), (int)(c >> 8 & 255), (int)(c & 255), dans_arrondi(gx, gy, z.l, z.h, r));
                melanger(p, (int)(i >> 16 & 255), (int)(i >> 8 & 255), (int)(i & 255), dans_arrondi(gx - 1, gy - 1, z.l - 2, z.h - 2, r - 1));
            }
        envoyer_toile_a(d, &t, image, gc, coin & 1 ? z.x + z.l - r : z.x, coin & 2 ? z.y + z.h - r : z.y);
    }
}

static const char *taille_lisible(long long o) {
    static char s[32];
    static const char *const u[] = { "o", "Ko", "Mo", "Go", "To" };
    double v = (double)o;
    int k = 0;
    while (v >= 1024 && k < 4) { v /= 1024; k++; }
    if (k == 0) snprintf(s, sizeof s, "%lld o", o);
    else {
        snprintf(s, sizeof s, v < 10 ? "%.1f %s" : "%.0f %s", v, u[k]);
        char *p = strchr(s, '.');
        if (p) *p = ',';
    }
    return s;
}

static const char *date_lisible(time_t t) {
    static char s[32];
    struct tm *m = localtime(&t);
    if (!t || !m) return "—";
    strftime(s, sizeof s, "%d/%m/%Y %H:%M", m);
    return s;
}

/* Un chemin trop long devient vide : rien ne s'ouvre, plutot que de toucher au mauvais fichier. */
static void joindre(char *but, const char *dossier, const char *nom) {
    if (snprintf(but, LONG, "%s%s%s", dossier, dossier[0] && dossier[strlen(dossier) - 1] == '/' ? "" : "/", nom) >= LONG) but[0] = 0;
}

static const char *base(const char *chemin) {
    const char *b = strrchr(chemin, '/');
    return b && b[1] ? b + 1 : chemin;
}

/* ---------- les icones des types de fichiers (d'apres la planche d'Alex) ---------- */

enum { G_TEXTE, G_IMAGE, G_VECTORIEL, G_VIDEO, G_AUDIO, G_PARTITION, G_TABLEUR, G_DIAPO, G_PDF, G_ACCOLADES, G_CHEVRONS, G_ARCHIVE,
       G_DISQUE, G_PAQUET, G_ENGRENAGE, G_INVITE, G_PYTHON, G_DOSSIER };
static const struct famille { const char *nom, *dit; unsigned teinte; int glyphe; } familles[] = {
    { "inconnu", "Fichier", 0x5a6069, G_TEXTE },        /* la premiere : ce qu'on ne connait pas */
    { "dossier", "Dossier", 0xf0891b, G_DOSSIER },
    { "image", "Image", 0xff7a18, G_IMAGE }, { "image2", "Image", 0xf0433a, G_IMAGE }, { "image3", "Image animée", 0xec1e79, G_IMAGE },
    { "vectoriel", "Dessin", 0x8b3dec, G_VECTORIEL }, { "photo", "Photo", 0x3b3f46, G_IMAGE }, { "video", "Vidéo", 0xe8322b, G_VIDEO },
    { "audio", "Musique", 0x1f7ae0, G_AUDIO }, { "audio2", "Son", 0x5bb522, G_AUDIO }, { "audio3", "Musique", 0x8b3dec, G_AUDIO },
    { "audio_ogg", "Musique", 0xe8721b, G_AUDIO }, { "audio_wma", "Musique", 0xd4267e, G_AUDIO }, { "audio_m4a", "Musique", 0x19a5cc, G_AUDIO },
    { "partition", "Partition", 0x6b4bb5, G_PARTITION }, { "texte", "Texte", 0x5a6069, G_TEXTE }, { "texte_rtf", "Texte", 0x3b3f46, G_TEXTE },
    { "document", "Document", 0x1f7ae0, G_TEXTE }, { "tableur", "Tableau", 0x3b9b2f, G_TABLEUR }, { "diapo", "Présentation", 0xe8721b, G_DIAPO },
    { "pdf", "Document PDF", 0xd92b2b, G_PDF }, { "balisage", "Texte", 0x8b3dec, G_TEXTE }, { "donnees", "Données", 0x2c5bd8, G_ACCOLADES },
    { "web", "Page web", 0xf07c1b, G_CHEVRONS }, { "style", "Feuille de style", 0xe0452f, G_ACCOLADES }, { "script", "Code", 0xe8901b, G_ACCOLADES },
    { "archive", "Archive", 0xf0b41b, G_ARCHIVE }, { "archive2", "Archive", 0x8b3dec, G_ARCHIVE }, { "archive3", "Archive", 0x2c6bd8, G_ARCHIVE },
    { "archive4", "Archive", 0x4a4f57, G_ARCHIVE }, { "disque", "Image de disque", 0x6e757e, G_DISQUE }, { "paquet", "Paquet", 0x19a5cc, G_PAQUET },
    { "paquet_deb", "Paquet", 0x3b9b2f, G_PAQUET }, { "paquet_snap", "Paquet", 0x7b3dd8, G_PAQUET }, { "paquet_flat", "Paquet", 0x3ba82f, G_PAQUET },
    { "binaire", "Programme Windows", 0xf07c1b, G_ENGRENAGE }, { "shell", "Script", 0xe8322b, G_INVITE }, { "python", "Script Python", 0xc4651b, G_PYTHON },
    { "service", "Service", 0x4a4f57, G_ENGRENAGE },
};
#define NB_FAMILLES ((int)(sizeof familles / sizeof *familles))

/* « extension famille », toutes a la suite */
static const char extensions[] =
    " png image webp image bmp image ico image ppm image pam image jpg image2 jpeg image2 heic image2 avif image2 gif image3"
    " svg vectoriel eps vectoriel ai vectoriel tif photo tiff photo raw photo cr2 photo nef photo arw photo dng photo"
    " mp4 video mkv video avi video mov video webm video wmv video m4v video mpg video mpeg video"
    " mp3 audio aac audio opus audio wav audio2 aiff audio2 flac audio3 ape audio3 ogg audio_ogg oga audio_ogg wma audio_wma"
    " mid partition midi partition m4a audio_m4a doc document docx document odt document"
    " xls tableur xlsx tableur ods tableur csv tableur tsv tableur ppt diapo pptx diapo odp diapo pdf pdf"
    " txt texte log texte conf texte cfg texte ini texte list texte rtf texte_rtf md balisage rst balisage adoc balisage"
    " json donnees yaml donnees yml donnees toml donnees xml donnees sql donnees html web htm web php web"
    " css style scss style less style js script ts script jsx script tsx script c script h script cpp script hpp script"
    " rs script go script java script rb script lua script pl script zip archive rar archive2 7z archive3"
    " tar archive4 gz archive4 xz archive4 bz2 archive4 zst archive4 tgz archive4 iso disque img disque vhd disque qcow2 disque"
    " app paquet appimage archive3 deb paquet_deb rpm paquet_deb snap paquet_snap flatpak paquet_flat flatpakref paquet_flat"
    " exe binaire msi binaire dll binaire sh shell bash shell zsh shell fish shell py python pyc python"
    " service service socket service timer service target service mount service desktop paquet ";

/* La famille d'un nom, et son extension en majuscules (« paquet.tar.gz » est une archive TAR.GZ). */
static int famille_de(const char *nom, int dossier, char *etiquette, size_t place) {
    static const char *const composees[] = { ".tar.gz", ".tar.xz", ".tar.bz2", ".tar.zst" };
    char bas[32], motif[40];
    size_t n = strlen(nom);
    const char *point = strrchr(nom, '.');
    etiquette[0] = 0;
    if (dossier) return 1;
    for (int i = 0; i < 4; i++) {
        size_t c = strlen(composees[i]);
        if (n > c && !strcasecmp(nom + n - c, composees[i])) point = nom + n - c;
    }
    if (!point || point == nom || !point[1] || strlen(point) > 12) return 0;
    for (n = 0; point[n + 1] && n + 1 < place; n++) etiquette[n] = (char)toupper((unsigned char)point[n + 1]);
    etiquette[n] = 0;
    if (strchr(point + 1, '.')) { for (int i = 0; i < NB_FAMILLES; i++) if (!strcmp(familles[i].nom, "archive4")) return i; }
    for (n = 0; point[n + 1]; n++) bas[n] = (char)tolower((unsigned char)point[n + 1]);
    bas[n] = 0;
    snprintf(motif, sizeof motif, " %s ", bas);
    const char *ou = strstr(extensions, motif);
    if (ou && sscanf(ou + strlen(motif), "%31s", bas) == 1)
        for (int i = 0; i < NB_FAMILLES; i++) if (!strcmp(familles[i].nom, bas)) return i;
    return 0;
}

/* Le symbole du centre : des traits, dans un carre de 0 a 1 */
static struct { float ax, ay, bx, by; } traits[128];
static int nb_traits;
static void T(double ax, double ay, double bx, double by) {
    if (nb_traits < 128) { traits[nb_traits].ax = (float)ax; traits[nb_traits].ay = (float)ay; traits[nb_traits].bx = (float)bx; traits[nb_traits++].by = (float)by; }
}
static void arc_(double cx, double cy, double rx, double ry, double debut, double tour) {      /* en degres, comme une montre a l'envers */
    int pas = (int)(fabs(tour) / 18) + 2;
    for (int i = 0; i < pas; i++) {
        double a = (debut + tour * i / pas) * M_PI / 180, b = (debut + tour * (i + 1) / pas) * M_PI / 180;
        T(cx + rx * cos(a), cy - ry * sin(a), cx + rx * cos(b), cy - ry * sin(b));
    }
}
static void cadre(double x, double y, double l, double h, double r) {
    T(x + r, y, x + l - r, y); T(x + l, y + r, x + l, y + h - r); T(x + l - r, y + h, x + r, y + h); T(x, y + h - r, x, y + r);
    if (r > 0) { arc_(x + r, y + r, r, r, 90, 90); arc_(x + l - r, y + r, r, r, 0, 90); arc_(x + l - r, y + h - r, r, r, 270, 90); arc_(x + r, y + h - r, r, r, 180, 90); }
}
static void suite(int n, const double *p) { for (int i = 0; i + 1 < n; i++) T(p[2 * i], p[2 * i + 1], p[2 * i + 2], p[2 * i + 3]); }
#define SUITE(...) do { const double p_[] = { __VA_ARGS__ }; suite((int)(sizeof p_ / sizeof *p_ / 2), p_); } while (0)

static void glyphe(int g) {
    nb_traits = 0;
    switch (g) {
    case G_IMAGE: cadre(0, 0, 1, 1, .12); arc_(.30, .30, .08, .08, 0, 360); SUITE(.10, .80, .40, .45, .62, .66, .75, .54, .92, .78); break;
    case G_VECTORIEL: T(.18, .82, .62, .20); SUITE(.58, .12, .82, .30, .70, .44, .48, .26, .58, .12); arc_(.20, .84, .07, .07, 0, 360); break;
    case G_VIDEO: cadre(0, .10, 1, .80, .12); SUITE(.40, .32, .72, .50, .40, .68, .40, .32); break;
    case G_AUDIO: arc_(.32, .74, .15, .12, 0, 360); T(.47, .74, .47, .18); SUITE(.47, .18, .86, .06, .86, .30); break;
    case G_PARTITION: cadre(.10, .22, .80, .56, 0); for (int i = 0; i < 4; i++) { double f = (double[]){ .28, .42, .58, .72 }[i]; T(f, .22, f, .78); } break;
    case G_TABLEUR: cadre(.08, .14, .84, .72, 0); T(.08, .38, .92, .38); T(.08, .62, .92, .62); T(.36, .14, .36, .86); T(.64, .14, .64, .86); break;
    case G_DIAPO: arc_(.50, .50, .36, .36, 0, 360); T(.50, .50, .50, .14); T(.50, .50, .84, .58); break;
    case G_PDF: SUITE(.20, .84, .50, .16, .80, .84); T(.33, .60, .67, .60); break;
    case G_ACCOLADES: SUITE(.38, .14, .26, .22, .26, .42, .16, .50, .26, .58, .26, .78, .38, .86);
                      SUITE(.62, .14, .74, .22, .74, .42, .84, .50, .74, .58, .74, .78, .62, .86); break;
    case G_CHEVRONS: SUITE(.34, .24, .12, .50, .34, .76); SUITE(.66, .24, .88, .50, .66, .76); T(.58, .14, .42, .86); break;
    case G_ARCHIVE: cadre(.14, 0, .72, 1, .10); T(.50, .02, .50, .46); cadre(.40, .48, .20, .26, 0); break;
    case G_DISQUE: arc_(.50, .50, .40, .40, 0, 360); arc_(.50, .50, .10, .10, 0, 360); break;
    case G_PAQUET: SUITE(.50, .06, .92, .28, .92, .72, .50, .94, .08, .72, .08, .28, .50, .06); SUITE(.08, .28, .50, .50, .92, .28); T(.50, .50, .50, .94); break;
    case G_ENGRENAGE: arc_(.50, .50, .16, .16, 0, 360); arc_(.50, .50, .34, .34, 0, 360);
                      for (int i = 0; i < 6; i++) { double a = i * M_PI / 3; T(.5 + .34 * cos(a), .5 + .34 * sin(a), .5 + .46 * cos(a), .5 + .46 * sin(a)); } break;
    case G_INVITE: SUITE(.16, .28, .44, .50, .16, .72); T(.52, .74, .86, .74); break;
    case G_PYTHON: arc_(.50, .33, .34, .25, 0, 180); arc_(.50, .67, .34, .25, 180, 180); T(.16, .33, .50, .33); T(.50, .67, .84, .67); break;
    case G_DOSSIER: SUITE(.06, .22, .42, .22, .52, .36, .94, .36, .94, .82, .06, .82, .06, .22); break;
    default: for (int i = 0; i < 4; i++) { double f = .24 + .18 * i; T(.12, f, i == 3 ? .62 : .88, f); } break;
    }
}

static double serrer(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* L'icone d'une famille sur un fond uni, dans un carre de c points. Au-dessus de 30 points, la bande du bas porte l'extension. */
static void dessiner_icone(struct toile *t, int f, int avec_bande, unsigned fond) {
    int c = t->l;
    double pas = 64.0 / c, plume = c >= 30 ? 2.3 : 3.6;        /* dans le carre de 64 */
    struct zone z = c >= 30 ? (struct zone){ 17, 13, 30, 30 } : (struct zone){ 15, 16, 34, 34 };
    unsigned k = familles[f].teinte;
    glyphe(familles[f].glyphe);
    for (int j = 0; j < c; j++)
        for (int i = 0; i < c; i++) {
            double u = (i + .5) * pas, v = (j + .5) * pas;
            /* le corps : de (4, 2) a (60, 62), coins de 9 */
            double dx = fabs(u - 32) - (28 - 9), dy = fabs(v - 32) - (30 - 9);
            double loin = hypot(dx > 0 ? dx : 0, dy > 0 ? dy : 0) + fmin(fmax(dx, dy), 0) - 9;
            double corps = serrer(.5 - loin / pas), force = v < 2 ? 1.18 : 1.18 - .30 * (v - 2) / 60;
            unsigned char *p = t->rvb + (j * c + i) * 3;
            p[0] = (unsigned char)(fond >> 16); p[1] = (unsigned char)(fond >> 8); p[2] = (unsigned char)fond;
            if (corps <= 0) continue;
            double pli = serrer(.5 + (u - v - 42) / pas / 1.414) * (v <= 18 && u >= 44), bande = avec_bande ? serrer(.5 + (v - 45) / pas) : 0;
            force = force * (1 - pli) * (1 - bande) + .66 * pli + .52 * bande * (1 - pli);
            int r = (int)((k >> 16 & 255) * force), g = (int)((k >> 8 & 255) * force), b = (int)((k & 255) * force);
            melanger(p, r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b, (int)(corps * 255));
            double pres = 1e9;
            for (int n = 0; n < nb_traits; n++) {
                double ax = z.x + traits[n].ax * z.l, ay = z.y + traits[n].ay * z.h, bx = z.x + traits[n].bx * z.l, by = z.y + traits[n].by * z.h;
                double lx = bx - ax, ly = by - ay, q = lx * lx + ly * ly, s = q > 0 ? serrer(((u - ax) * lx + (v - ay) * ly) / q) : 0;
                double e = hypot(u - ax - s * lx, v - ay - s * ly);
                if (e < pres) pres = e;
            }
            melanger(p, 255, 255, 255, (int)(serrer(.5 - (pres - plume / 2) / pas) * corps * 255));
        }
}

/* Les icones deja dessinees : une image par (famille, extension, taille, fond) */
static struct { int famille, taille; unsigned fond; char etiquette[12]; Pixmap p; } gardees[256];
static int nb_gardees;

static void poser_icone_de(const struct element *e, int taille, const char *fond, int x, int y) {
    char etiquette[12];
    int f = famille_de(e->nom, e->dossier, etiquette, sizeof etiquette), bande = taille >= 30 && etiquette[0];
    unsigned teinte = rvb(fond);
    Pixmap p = None;
    if (!bande) etiquette[0] = 0;
    for (int i = 0; i < nb_gardees && !p; i++)
        if (gardees[i].famille == f && gardees[i].taille == taille && gardees[i].fond == teinte && !strcmp(gardees[i].etiquette, etiquette)) p = gardees[i].p;
    if (!p) {
        static unsigned char points[GRANDE * GRANDE * 3];
        struct toile t = { taille, taille, points };
        dessiner_icone(&t, f, bande, teinte);
        if (nb_gardees == 256) { for (int i = 0; i < 256; i++) XFreePixmap(d, gardees[i].p); nb_gardees = 0; }
        p = XCreatePixmap(d, fen, (unsigned)taille, (unsigned)taille, (unsigned)DefaultDepth(d, ecran));
        envoyer_toile(d, &t, p, gc_icone);
        if (bande) {            /* l'extension, en blanc, au milieu de la bande */
            XftFont *police = f_bande[strlen(etiquette) <= 4 ? 0 : strlen(etiquette) <= 6 ? 1 : 2];
            XftDraw *sur = XftDrawCreate(d, p, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
            int l = mesurer(police, etiquette), milieu = taille * 107 / 128;
            if (sur) {
                XftDrawStringUtf8(sur, encre("#ffffff"), police, (taille - l) / 2, milieu + (police->ascent - police->descent) / 2 + 1,
                                  (const FcChar8 *)etiquette, (int)strlen(etiquette));
                XftDrawDestroy(sur);
            }
        }
        gardees[nb_gardees].famille = f; gardees[nb_gardees].taille = taille; gardees[nb_gardees].fond = teinte;
        snprintf(gardees[nb_gardees].etiquette, sizeof gardees[0].etiquette, "%s", etiquette);
        gardees[nb_gardees++].p = p;
    }
    XCopyArea(d, p, image, gc, 0, 0, (unsigned)taille, (unsigned)taille, x, y);
}

/* ---------- la corbeille (rangee comme le veut freedesktop.org) ---------- */

static void dossier_corbeille(char *but, const char *quoi) { if (snprintf(but, LONG, "%s/.local/share/Trash/%s", maison, quoi) >= LONG) but[0] = 0; }

static int preparer_corbeille(void) {
    static const char *const etapes[] = { "/.local", "/.local/share", "/.local/share/Trash", "/.local/share/Trash/files", "/.local/share/Trash/info" };
    char c[LONG];
    for (int i = 0; i < 5; i++) {
        snprintf(c, sizeof c, "%s%s", maison, etapes[i]);
        if (mkdir(c, 0700) && errno != EEXIST) return -1;
    }
    return 0;
}

/* Met `chemin` a la corbeille ; 0 si c'est fait, sinon `pourquoi` le dit. */
static int jeter(const char *chemin, char *pourquoi, size_t place) {
    char fichiers[LONG], infos[LONG], but[LONG], fiche[LONG + 320], nom[300], quand[32];
    time_t t = time(NULL);
    struct tm *m = localtime(&t);
    struct stat s;
    int f = -1;
    if (preparer_corbeille()) { snprintf(pourquoi, place, "La corbeille ne peut pas être créée : %s.", strerror(errno)); return -1; }
    dossier_corbeille(fichiers, "files");
    dossier_corbeille(infos, "info");
    if (!strncmp(chemin, fichiers, strlen(fichiers) - 6)) { snprintf(pourquoi, place, "C'est déjà dans la corbeille."); return -1; }
    for (int n = 1; n < 1000 && f < 0; n++) {
        if (n == 1) snprintf(nom, sizeof nom, "%.250s", base(chemin)); else snprintf(nom, sizeof nom, "%.250s %d", base(chemin), n);
        joindre(but, fichiers, nom);
        snprintf(fiche, sizeof fiche, "%s/%s.trashinfo", infos, nom);
        if (!lstat(but, &s)) continue;
        f = open(fiche, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (f < 0 && errno != EEXIST) break;
    }
    if (f < 0) { snprintf(pourquoi, place, "La corbeille ne s'écrit pas : %s.", strerror(errno)); return -1; }
    FILE *sortie = fdopen(f, "w");
    if (!sortie) { close(f); unlink(fiche); snprintf(pourquoi, place, "La corbeille ne s'écrit pas."); return -1; }
    fputs("[Trash Info]\nPath=", sortie);
    for (const unsigned char *p = (const unsigned char *)chemin; *p; p++)
        if (isalnum(*p) || strchr("/-_.~", *p)) fputc(*p, sortie); else fprintf(sortie, "%%%02X", *p);
    strftime(quand, sizeof quand, "%Y-%m-%dT%H:%M:%S", m ? m : gmtime(&t));
    fprintf(sortie, "\nDeletionDate=%s\n", quand);
    if (fclose(sortie)) { unlink(fiche); snprintf(pourquoi, place, "La corbeille ne s'écrit pas : %s.", strerror(errno)); return -1; }
    if (rename(chemin, but)) {
        snprintf(pourquoi, place, errno == EXDEV ? "« %s » est sur un autre disque que la corbeille : LexOS ne sait pas encore le jeter."
                 : errno == EACCES || errno == EPERM ? "Mise à la corbeille refusée : tu n'as pas les droits sur « %s »." : "« %s » ne va pas à la corbeille.", base(chemin));
        unlink(fiche);
        return -1;
    }
    return 0;
}

/* D'ou vient un element de la corbeille, et quand il a ete jete */
static void lire_fiche(struct element *e) {
    char infos[LONG], fiche[LONG + 300], ligne[3 * LONG];
    dossier_corbeille(infos, "info");
    snprintf(fiche, sizeof fiche, "%s/%s.trashinfo", infos, e->nom);
    FILE *f = fopen(fiche, "r");
    e->origine[0] = e->jete[0] = 0;
    if (!f) return;
    while (fgets(ligne, sizeof ligne, f)) {
        ligne[strcspn(ligne, "\r\n")] = 0;
        if (!strncmp(ligne, "Path=", 5)) {
            size_t n = 0;
            for (const char *p = ligne + 5; *p && n + 1 < sizeof e->origine; p++) {
                unsigned v;
                if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2]) && sscanf(p + 1, "%2x", &v) == 1) { e->origine[n++] = (char)v; p += 2; }
                else e->origine[n++] = *p;
            }
            e->origine[n] = 0;
        } else if (!strncmp(ligne, "DeletionDate=", 13)) {
            int a, mo, j, h, mi;
            if (sscanf(ligne + 13, "%d-%d-%dT%d:%d", &a, &mo, &j, &h, &mi) == 5) snprintf(e->jete, sizeof e->jete, "%02d/%02d/%04d %02d:%02d", j % 100, mo % 100, a % 10000, h % 100, mi % 100);
        }
    }
    fclose(f);
}

static int restaurer(const struct element *e, char *pourquoi, size_t place) {
    char fichiers[LONG], infos[LONG], de[LONG], fiche[LONG + 300], parent[LONG];
    struct stat s;
    dossier_corbeille(fichiers, "files");
    dossier_corbeille(infos, "info");
    joindre(de, fichiers, e->nom);
    if (e->origine[0] != '/') { snprintf(pourquoi, place, "La corbeille ne sait plus d'où vient « %s ».", e->nom); return -1; }
    if (!lstat(e->origine, &s)) { snprintf(pourquoi, place, "« %.250s » existe déjà à sa place : rien n'est remplacé.", e->origine); return -1; }
    snprintf(parent, sizeof parent, "%s", e->origine);
    char *b = strrchr(parent, '/');
    if (b && b != parent) *b = 0; else strcpy(parent, "/");
    if (stat(parent, &s) || !S_ISDIR(s.st_mode)) { snprintf(pourquoi, place, "Son dossier, %s, n'existe plus.", parent); return -1; }
    if (rename(de, e->origine)) { snprintf(pourquoi, place, "« %s » ne revient pas : %s.", e->nom, strerror(errno)); return -1; }
    snprintf(fiche, sizeof fiche, "%s/%s.trashinfo", infos, e->nom);
    unlink(fiche);
    return 0;
}

/* ---------- copier, deplacer, effacer : dans le processus de travail ---------- */

/* Efface tout, sans jamais suivre un lien. Ne sert qu'a vider la corbeille, et apres une copie d'un disque a l'autre. */
static int effacer_arbre(const char *chemin) {
    struct stat s;
    if (lstat(chemin, &s)) return -1;
    if (S_ISDIR(s.st_mode)) {
        DIR *dos = opendir(chemin);
        struct dirent *e;
        int mal = 0;
        if (!dos) return -1;
        while ((e = readdir(dos))) {
            char c[LONG];
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            joindre(c, chemin, e->d_name);
            mal |= effacer_arbre(c);
        }
        closedir(dos);
        return rmdir(chemin) | mal;
    }
    return unlink(chemin);
}

static int copier_arbre(const char *de, const char *vers) {
    struct stat s;
    if (lstat(de, &s)) return -1;
    if (S_ISLNK(s.st_mode)) {
        char cible[LONG];
        ssize_t n = readlink(de, cible, sizeof cible - 1);
        if (n < 0) return -1;
        cible[n] = 0;
        return symlink(cible, vers);
    }
    if (S_ISDIR(s.st_mode)) {
        DIR *dos = opendir(de);
        struct dirent *e;
        int mal = 0;
        if (!dos) return -1;
        if (mkdir(vers, 0700) && errno != EEXIST) { closedir(dos); return -1; }
        while (!mal && (e = readdir(dos))) {
            char a[LONG], b[LONG];
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            joindre(a, de, e->d_name);
            joindre(b, vers, e->d_name);
            mal = copier_arbre(a, b);
        }
        closedir(dos);
        if (!mal) chmod(vers, s.st_mode & 07777);
        return mal;
    }
    if (!S_ISREG(s.st_mode)) { errno = EINVAL; return -1; }       /* un tube, un peripherique : on n'y touche pas */
    int a = open(de, O_RDONLY), b = a < 0 ? -1 : open(vers, O_WRONLY | O_CREAT | O_EXCL, 0600), mal = a < 0 || b < 0;
    static char bloc[65536];
    ssize_t n = 0;
    while (!mal && (n = read(a, bloc, sizeof bloc)) > 0)
        for (ssize_t fait = 0, k; fait < n; fait += k) if ((k = write(b, bloc + fait, (size_t)(n - fait))) <= 0) { mal = 1; break; }
    if (n < 0) mal = 1;
    int e = errno;
    if (b >= 0) {
        struct timespec dates[2] = { s.st_atim, s.st_mtim };
        fchmod(b, s.st_mode & 07777);
        futimens(b, dates);
        if (close(b)) { mal = 1; e = errno; }
        if (mal) unlink(vers);                  /* notre copie a moitie faite, rien d'autre */
    }
    if (a >= 0) close(a);
    errno = e;
    return mal ? -1 : 0;
}

/* ---------- lire un dossier ---------- */

static int comparer(const void *a, const void *b) {
    const struct element *x = a, *y = b;
    char p[256], q[256];
    if (x->dossier != y->dossier) return y->dossier - x->dossier;
    simplifier(x->nom, p, sizeof p);
    simplifier(y->nom, q, sizeof q);
    int c = strcmp(p, q);
    return c ? c : strcmp(x->nom, y->nom);
}

static void filtrer(void) {
    char bout[64], nom[256];
    simplifier(cherche, bout, sizeof bout);
    nb_montres = 0;
    for (int i = 0; i < nb_elements; i++) {
        simplifier(elements[i].nom, nom, sizeof nom);
        if (!bout[0] || strstr(nom, bout)) montres[nb_montres++] = i;
    }
}

static const char *vrai_dossier(void) {
    static char c[LONG];
    if (!en_corbeille()) return ici;
    dossier_corbeille(c, "files");
    return c;
}

/* Relit le dossier courant ; `garder` : le nom a laisser choisi. 0 s'il ne se lit pas (l'etat dit pourquoi). */
static int relire(const char *garder) {
    char voulu[256] = "";
    struct stat s;
    DIR *dos;
    struct dirent *e;
    int place = 0;
    if (garder) snprintf(voulu, sizeof voulu, "%s", garder);
    else if (choisi >= 0 && choisi < nb_montres) snprintf(voulu, sizeof voulu, "%s", elements[montres[choisi]].nom);
    if (en_corbeille()) preparer_corbeille();
    dos = opendir(vrai_dossier());
    if (!dos) {
        dire(ROUGE, errno == EACCES ? "Lecture de %s refusée : tu n'as pas les droits sur ce dossier." : errno == ENOENT ? "%s n'existe plus."
             : errno == ENOTDIR ? "%s n'est pas un dossier." : "%s ne se lit pas.", ici);
        return 0;
    }
    nb_elements = 0;
    while ((e = readdir(dos))) {
        char c[LONG];
        struct element *el;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || (e->d_name[0] == '.' && !caches && !en_corbeille())) continue;
        if (nb_elements == place) {
            int avant = place;
            place = place ? place * 2 : 128;
            struct element *plus = realloc(elements, (size_t)place * sizeof *elements);
            int *vus = realloc(montres, (size_t)place * sizeof *montres);
            if (vus) montres = vus;
            if (plus) elements = plus;
            if (!plus || !vus) { place = avant; break; }       /* plus de memoire : on garde la place qu'ont les deux listes */
        }
        el = &elements[nb_elements++];
        memset(el, 0, sizeof *el);
        snprintf(el->nom, sizeof el->nom, "%s", e->d_name);
        joindre(c, vrai_dossier(), e->d_name);
        if (lstat(c, &s)) el->illisible = 1;
        else {
            el->lien = S_ISLNK(s.st_mode);
            el->modifie = s.st_mtime;
            el->taille = s.st_size;
            if (el->lien && !stat(c, &s)) el->taille = s.st_size;
            el->dossier = S_ISDIR(s.st_mode);
            if (el->dossier) el->taille = 0;
        }
        if (en_corbeille()) lire_fiche(el);
    }
    closedir(dos);
    if (nb_elements) qsort(elements, (size_t)nb_elements, sizeof *elements, comparer);
    vu_le = stat(vrai_dossier(), &s) ? 0 : s.st_mtime;
    filtrer();
    choisi = -1;
    for (int i = 0; i < nb_montres && voulu[0]; i++) if (!strcmp(elements[montres[i]].nom, voulu)) choisi = i;
    return 1;
}

static void compter(void) {
    struct statfs s;
    char libre[48] = "";
    if (!statfs(vrai_dossier(), &s) && s.f_blocks) snprintf(libre, sizeof libre, " · %s libres", taille_lisible((long long)s.f_bavail * (long long)s.f_bsize));
    if (en_corbeille() && !nb_elements) dire(SECOND, "La corbeille est vide%s.", libre);
    else if (en_corbeille()) dire(SECOND, "%d élément%s dans la corbeille%s.", nb_elements, nb_elements > 1 ? "s" : "", libre);
    else dire(SECOND, "%d élément%s dans %s%s.", nb_elements, nb_elements > 1 ? "s" : "", ici, libre);
}

static int aller(const char *chemin, int noter) {
    char avant[LONG], propre[LONG], vrai[PATH_MAX];
    struct stat s;
    snprintf(avant, sizeof avant, "%s", ici);
    if (!strcmp(chemin, CORBEILLE)) strcpy(propre, CORBEILLE);
    else {
        if (chemin[0] == '~') snprintf(propre, sizeof propre, "%s%s", maison, chemin + 1); else snprintf(propre, sizeof propre, "%s", chemin);
        if (stat(propre, &s) || !S_ISDIR(s.st_mode) || !realpath(propre, vrai) || strlen(vrai) >= LONG) {
            dire(ROUGE, "%s n'est pas un dossier où l'on peut aller.", chemin);
            return 0;
        }
        strcpy(propre, vrai);
    }
    snprintf(ici, sizeof ici, "%s", propre);
    if (!relire("")) { snprintf(ici, sizeof ici, "%s", avant); relire(""); return 0; }
    if (noter && strcmp(avant, ici)) {
        if (nb_histoire == 64) { free(histoire[0]); memmove(histoire, histoire + 1, 63 * sizeof *histoire); nb_histoire--; }
        if ((histoire[nb_histoire] = strdup(avant))) nb_histoire++;
    }
    cherche[0] = 0;
    filtrer();
    defile = 0;
    saisie = RIEN;
    compter();
    return 1;
}

/* ---------- les boites de dialogue, dessinees dans la fenetre ---------- */

enum { D_RIEN, D_NOUVEAU, D_RENOMMER, D_JETER, D_REMPLACER, D_VIDER, D_PROPRIETES };
static struct {
    int genre, nb_lignes, nb_choix, avec_champ;
    char titre[64], lignes[9][LONG + 64], champ[256];
    const char *choix[3];
    struct zone z, z_choix[3];
    char sujet[256];
} dialogue;

static void fermer_dialogue(void) { dialogue.genre = D_RIEN; }

static void ouvrir_dialogue(int genre, const char *titre, const char *a, const char *b, const char *c) {
    memset(&dialogue, 0, sizeof dialogue);
    dialogue.genre = genre;
    snprintf(dialogue.titre, sizeof dialogue.titre, "%s", titre);
    dialogue.choix[0] = a; dialogue.choix[1] = b; dialogue.choix[2] = c;
    dialogue.nb_choix = c ? 3 : b ? 2 : 1;
    saisie = RIEN;
}

static void ligne_dialogue(const char *format, ...) {
    va_list a;
    if (dialogue.nb_lignes == 9) return;
    va_start(a, format);
    vsnprintf(dialogue.lignes[dialogue.nb_lignes++], sizeof dialogue.lignes[0], format, a);
    va_end(a);
}

static void dessiner_dialogue(void) {
    int l = 460, h = 66 + dialogue.nb_lignes * 22 + (dialogue.avec_champ ? 44 : 0) + 52;
    if (l > largeur - 40) l = largeur - 40;
    struct zone z = { (largeur - l) / 2, (hauteur - h) / 2, l, h };
    dialogue.z = z;
    boite(z, 10, FOND, ORANGE, PANNEAU);
    ecrire(f_gras, TEXTE, z.x + 20, z.y + 28, dialogue.titre);
    int y = z.y + 62;
    for (int i = 0; i < dialogue.nb_lignes; i++, y += 22) ecrire(f_texte, SECOND, z.x + 20, y, couper(f_texte, dialogue.lignes[i], l - 40));
    if (dialogue.avec_champ) {
        struct zone c = { z.x + 20, y - 6, l - 40, H_BOUTON };
        boite(c, 8, PANNEAU, ORANGE, FOND);
        int fin = ecrire(f_texte, TEXTE, c.x + 10, c.y + c.h / 2, couper(f_texte, dialogue.champ, c.l - 24));
        remplir(ORANGE, fin + 1, c.y + 8, 1, c.h - 16);
    }
    int x = z.x + l - 20;
    for (int i = dialogue.nb_choix - 1; i >= 0; i--) {
        int lb = mesurer(i == 0 ? f_gras : f_texte, dialogue.choix[i]) + 28;
        struct zone b = { x - lb, z.y + h - 20 - H_BOUTON, lb, H_BOUTON };
        dialogue.z_choix[i] = b;
        if (i == 0) boite(b, 8, PANNEAU, ORANGE, ORANGE); else boite(b, 8, PANNEAU, BORDURE, HAUT);
        ecrire(i == 0 ? f_gras : f_texte, i == 0 ? "#16110b" : TEXTE, b.x + (lb - mesurer(i == 0 ? f_gras : f_texte, dialogue.choix[i])) / 2, b.y + b.h / 2, dialogue.choix[i]);
        x -= lb + 8;
    }
}

/* ---------- dessiner ---------- */

static int hauteur_contenu(void) {
    if (!en_icones) return nb_montres * H_LIGNE;
    int par_rang = (z_liste.l - 16) / L_CASE;
    return par_rang > 0 ? (nb_montres + par_rang - 1) / par_rang * H_CASE + 8 : 0;
}
static int haut_liste(void) { return z_liste.y + 1 + (en_icones ? 0 : H_LIGNE); }       /* sous les titres des colonnes */
static int place_liste(void) { return z_liste.y + z_liste.h - 1 - haut_liste(); }
static int fin_defile(void) { int f = hauteur_contenu() - place_liste(); return f > 0 ? f : 0; }

static struct zone case_de(int i) {
    if (!en_icones) return (struct zone){ z_liste.x + 1, haut_liste() + i * H_LIGNE - defile, z_liste.l - 2, H_LIGNE };
    int par_rang = (z_liste.l - 16) / L_CASE;
    if (par_rang < 1) par_rang = 1;
    return (struct zone){ z_liste.x + 8 + i % par_rang * L_CASE, haut_liste() + 8 + i / par_rang * H_CASE - defile, L_CASE, H_CASE };
}

static void voir_choisi(void) {
    if (choisi < 0) return;
    struct zone z = case_de(choisi);
    if (z.y < haut_liste()) defile -= haut_liste() - z.y;
    else if (z.y + z.h > haut_liste() + place_liste()) defile += z.y + z.h - haut_liste() - place_liste();
    if (defile > fin_defile()) defile = fin_defile();
    if (defile < 0) defile = 0;
}

static struct zone barre_defile(void) {
    int total = hauteur_contenu(), place = place_liste();
    if (total <= place || place < 40) return (struct zone){ 0, 0, 0, 0 };
    int h = place * place / total < 28 ? 28 : place * place / total;
    return (struct zone){ z_liste.x + z_liste.l - 9, haut_liste() + (place - h) * defile / (total - place), 6, h };
}

static void ajouter_bouton(int action, const char *nom, struct zone z, int eteint) {
    if (nb_boutons == 32) return;
    struct bouton *b = &boutons[nb_boutons++];
    memset(b, 0, sizeof *b);
    b->z = z; b->action = action; b->eteint = eteint;
    snprintf(b->nom, sizeof b->nom, "%s", nom);
}

/* Ou va chaque chose, selon la taille de la fenetre et l'endroit ou l'on est */
static void disposer(void) {
    static const char *const usuels[] = { "Bureau", "Documents", "Images", "Musique", "Téléchargements", "Vidéos" };
    int x = MARGE, y = 66, l;
    struct stat s;
    char c[LONG];
    nb_boutons = 0;
    ajouter_bouton(A_RETOUR, "", (struct zone){ x, y, 38, H_BOUTON }, !nb_histoire);
    x += 46;
    l = mesurer(f_texte, "Dossier parent") + 28;
    ajouter_bouton(A_PARENT, "Dossier parent", (struct zone){ x, y, l, H_BOUTON }, en_corbeille() || !strcmp(ici, "/"));
    x += l + 8;
    l = mesurer(f_texte, "Vue icônes") + 28;
    ajouter_bouton(A_VUE, en_icones ? "Vue liste" : "Vue icônes", (struct zone){ largeur - MARGE - l, y, l, H_BOUTON }, 0);
    z_cherche = (struct zone){ largeur - MARGE - l - 8 - 220, y, 220, H_BOUTON };
    z_chemin = (struct zone){ x, y, z_cherche.x - 8 - x, H_BOUTON };

    x = MARGE; y += H_BOUTON + 8;
    for (int i = -1; i < 8; i++) {
        const char *nom = i < 0 ? "Dossier personnel" : i < 6 ? usuels[i] : i == 6 ? "Ordinateur" : "Corbeille";
        if (i < 0) snprintf(c, sizeof c, "%s", maison); else if (i < 6) joindre(c, maison, usuels[i]); else strcpy(c, i == 6 ? "/" : CORBEILLE);
        if (i >= 0 && i < 6 && (stat(c, &s) || !S_ISDIR(s.st_mode))) continue;
        l = mesurer(f_petit, nom) + 24;
        if (x + l > largeur - MARGE) break;
        ajouter_bouton(A_USUEL, nom, (struct zone){ x, y, l, 28 }, 0);
        snprintf(boutons[nb_boutons - 1].chemin, LONG, "%s", c);
        boutons[nb_boutons - 1].allume = !strcmp(c, ici);
        x += l + 6;
    }
    y += 28 + 8;
    z_liste = (struct zone){ MARGE, y, largeur - 2 * MARGE, hauteur - y - 8 - H_BOUTON - 8 - 22 };

    static const struct { int action; const char *nom; } ordinaires[] = {
        { A_OUVRIR, "Ouvrir" }, { A_NOUVEAU, "Nouveau dossier" }, { A_RENOMMER, "Renommer" }, { A_COPIER, "Copier" }, { A_COUPER, "Couper" },
        { A_COLLER, "Coller ici" }, { A_PROPRIETES, "Propriétés" }, { A_CORBEILLE, "Mettre à la corbeille" } },
        jetes[] = { { A_RESTAURER, "Restaurer" }, { A_PROPRIETES, "Propriétés" }, { A_VIDER, "Vider la corbeille" } };
    int n = en_corbeille() ? 3 : 8, sans = choisi < 0;
    x = MARGE; y = z_liste.y + z_liste.h + 8;
    for (int i = 0; i < n; i++) {
        int a = en_corbeille() ? jetes[i].action : ordinaires[i].action;
        const char *nom = en_corbeille() ? jetes[i].nom : ordinaires[i].nom;
        l = mesurer(f_texte, nom) + 22;
        ajouter_bouton(a, nom, (struct zone){ x, y, l, H_BOUTON },
                       a == A_NOUVEAU ? 0 : a == A_COLLER ? !presse[0] || travail > 0 : a == A_VIDER ? !nb_elements || travail > 0 : sans);
        x += l + 6;
    }
    if (defile > fin_defile()) defile = fin_defile();
}

static void dessiner_bouton(int i) {
    struct bouton *b = &boutons[i];
    int sur = i == survol && !b->eteint && !dialogue.genre, petit = b->action == A_USUEL;
    XftFont *f = petit ? f_petit : f_texte;
    if (petit) boite(b->z, 8, FOND, b->allume || sur ? ORANGE : BORDURE, b->allume ? HAUT : PANNEAU);
    else boite(b->z, 8, FOND, sur ? ORANGE : b->eteint ? "#23262c" : BORDURE, HAUT);
    const char *teinte = b->eteint ? FAIBLE : petit && b->allume ? ORANGE : TEXTE;
    if (b->action == A_RETOUR) {            /* la fleche du retour */
        int cx = b->z.x + b->z.l / 2, cy = b->z.y + b->z.h / 2;
        XSetForeground(d, gc, pixel(teinte));
        XSetLineAttributes(d, gc, 2, LineSolid, CapRound, JoinRound);
        XDrawLine(d, image, gc, cx - 7, cy, cx + 7, cy);
        XDrawLine(d, image, gc, cx - 7, cy, cx - 1, cy - 6);
        XDrawLine(d, image, gc, cx - 7, cy, cx - 1, cy + 6);
        XSetLineAttributes(d, gc, 0, LineSolid, CapButt, JoinMiter);
    } else ecrire(f, teinte, b->z.x + (b->z.l - mesurer(f, b->nom)) / 2, b->z.y + b->z.h / 2, b->nom);
}

static void dessiner_champ(struct zone z, const char *texte, const char *vide, int actif) {
    boite(z, 8, FOND, actif ? ORANGE : BORDURE, FOND);
    if (!texte[0] && !actif) { ecrire(f_texte, FAIBLE, z.x + 10, z.y + z.h / 2, couper(f_texte, vide, z.l - 20)); return; }
    /* un texte trop long : on montre la fin, la ou l'on ecrit */
    const char *t = texte;
    while (*t && mesurer(f_texte, t) > z.l - 24) do t++; while (((unsigned char)*t & 0xC0) == 0x80);
    int fin = ecrire(f_texte, TEXTE, z.x + 10, z.y + z.h / 2, t);
    if (actif) remplir(ORANGE, fin + 1, z.y + 8, 1, z.h - 16);
}

static void dessiner_liste(void) {
    XRectangle coupe = { (short)(z_liste.x + 1), (short)haut_liste(), (unsigned short)(z_liste.l - 2), (unsigned short)(place_liste() > 0 ? place_liste() : 0) };
    int l_nom = z_liste.l - 2 - (en_corbeille() ? 440 : 250), x2 = z_liste.x + 1 + l_nom, x3 = x2 + (en_corbeille() ? 290 : 100);
    boite(z_liste, 8, FOND, BORDURE, FOND);
    if (l_nom < 160) { l_nom = z_liste.l - 2; x2 = x3 = largeur; }
    XSetClipRectangles(d, gc, 0, 0, &coupe, 1, Unsorted);
    XftDrawSetClipRectangles(dessin, 0, 0, &coupe, 1);
    for (int i = 0; i < nb_montres; i++) {
        struct element *e = &elements[montres[i]];
        struct zone z = case_de(i);
        int lui = i == choisi;
        if (z.y + z.h <= haut_liste() || z.y >= haut_liste() + place_liste()) continue;
        const char *teinte = lui ? ORANGE : e->illisible ? FAIBLE : TEXTE;
        if (en_icones) {
            const char *fond = lui ? HAUT : FOND;
            if (lui) boite((struct zone){ z.x + 3, z.y + 2, z.l - 6, z.h - 4 }, 8, FOND, BORDURE, HAUT);
            poser_icone_de(e, GRANDE, fond, z.x + (z.l - GRANDE) / 2, z.y + 10);
            const char *nom = couper(f_petit, e->nom, z.l - 14);
            ecrire(f_petit, teinte, z.x + (z.l - mesurer(f_petit, nom)) / 2, z.y + 10 + GRANDE + 14, nom);
        } else {
            const char *fond = lui ? HAUT : i % 2 ? PAIRE : FOND;
            int m = z.y + z.h / 2;
            remplir(fond, z.x, z.y, z.l, z.h);
            poser_icone_de(e, PETITE, fond, z.x + 10, z.y + (z.h - PETITE) / 2);
            ecrire(f_texte, teinte, z.x + 40, m, couper(f_texte, e->nom, l_nom - 52));
            if (en_corbeille()) {
                ecrire(f_texte, lui ? ORANGE : SECOND, x2 + 8, m, couper(f_texte, e->origine[0] ? e->origine : "—", x3 - x2 - 16));
                ecrire(f_texte, lui ? ORANGE : SECOND, x3 + 8, m, e->jete[0] ? e->jete : "—");
            } else if (x2 < largeur) {
                ecrire(f_texte, lui ? ORANGE : SECOND, x2 + 8, m, e->dossier ? "—" : taille_lisible(e->taille));
                ecrire(f_texte, lui ? ORANGE : SECOND, x3 + 8, m, date_lisible(e->modifie));
            }
        }
    }
    if (!nb_montres) {
        const char *vide = cherche[0] ? "Rien ne porte ce nom ici." : en_corbeille() ? "La corbeille est vide." : "Ce dossier est vide.";
        ecrire(f_texte, FAIBLE, z_liste.x + (z_liste.l - mesurer(f_texte, vide)) / 2, haut_liste() + place_liste() / 2, vide);
    }
    XSetClipMask(d, gc, None);
    XftDrawSetClip(dessin, 0);
    if (!en_icones) {                       /* les titres des colonnes */
        int y = z_liste.y + 1, m = y + H_LIGNE / 2;
        boite((struct zone){ z_liste.x, z_liste.y, z_liste.l, H_LIGNE + 1 }, 8, FOND, BORDURE, PANNEAU);
        remplir(PANNEAU, z_liste.x + 1, y + H_LIGNE - 10, z_liste.l - 2, 10);       /* le bas des titres n'est pas rond */
        remplir(BORDURE, z_liste.x, y + H_LIGNE - 10, 1, 10);
        remplir(BORDURE, z_liste.x + z_liste.l - 1, y + H_LIGNE - 10, 1, 10);
        remplir(BORDURE, z_liste.x + 1, y + H_LIGNE - 1, z_liste.l - 2, 1);
        ecrire(f_petit, SECOND, z_liste.x + 41, m, "Nom");
        if (x2 < largeur) {
            ecrire(f_petit, SECOND, x2 + 8, m, en_corbeille() ? "Venait de" : "Taille");
            ecrire(f_petit, SECOND, x3 + 8, m, en_corbeille() ? "Jeté le" : "Modifié");
        }
    }
    struct zone b = barre_defile();
    if (b.h) boite(b, 3, FOND, tire_barre >= 0 ? "#c25a10" : "#333942", tire_barre >= 0 ? "#c25a10" : "#333942");
}

static void montrer(void) { XCopyArea(d, image, fen, gc, 0, 0, (unsigned)largeur, (unsigned)hauteur, 0, 0); }

static void tout_dessiner(void) {
    disposer();
    remplir(FOND, 0, 0, largeur, hauteur);
    ecrire(f_titre, TEXTE, MARGE, 24, en_corbeille() ? "Corbeille" : NOM);
    ecrire(f_petit, SECOND, MARGE, 48, couper(f_petit, en_corbeille() ? "Ce que tu as jeté. On peut tout restaurer, tant que la corbeille n'est pas vidée."
           : "Tes dossiers. Supprimer met à la corbeille, d'où l'on peut revenir.", largeur - 2 * MARGE));
    for (int i = 0; i < nb_boutons; i++) dessiner_bouton(i);
    dessiner_champ(z_chemin, saisie == CHEMIN ? chemin_tape : en_corbeille() ? "Corbeille" : ici, "", saisie == CHEMIN);
    dessiner_champ(z_cherche, cherche, "Rechercher dans ce dossier…", saisie == CHERCHE);
    dessiner_liste();
    ecrire(f_petit, teinte_etat, MARGE, hauteur - 15, couper(f_petit, etat, largeur - 2 * MARGE));
    if (dialogue.genre) dessiner_dialogue();
    montrer();
}

/* ---------- les actions ---------- */

static struct element *le_choisi(void) { return choisi >= 0 && choisi < nb_montres ? &elements[montres[choisi]] : NULL; }

static void chemin_de(const struct element *e, char *but) { joindre(but, vrai_dossier(), e->nom); }

static int nom_valable(const char *nom) {
    if (!nom[0] || !strcmp(nom, ".") || !strcmp(nom, "..")) { dire(JAUNE, "Il faut un nom."); return 0; }
    if (strchr(nom, '/')) { dire(JAUNE, "Un nom ne peut pas contenir « / »."); return 0; }
    return 1;
}

/* Les guillemets du shell autour d'un chemin */
static void entre_guillemets(const char *chemin, char *but, size_t place) {
    size_t n = 0;
    but[n++] = '\'';
    for (; *chemin && n + 6 < place; chemin++) {
        if (*chemin == '\'') { memcpy(but + n, "'\\''", 4); n += 4; } else but[n++] = *chemin;
    }
    but[n++] = '\'';
    but[n] = 0;
}

static void ouvrir(struct element *e) {
    char chemin[LONG], cite[2 * LONG], commande[2 * LONG + 64], etiquette[12];
    unsigned char debut[4096];
    struct stat s;
    chemin_de(e, chemin);
    if (en_corbeille()) { dire(JAUNE, "Restaure d'abord « %s » : on n'ouvre rien dans la corbeille.", e->nom); return; }
    if (e->dossier) { aller(chemin, 1); return; }
    int f = open(chemin, O_RDONLY), g = famille_de(e->nom, 0, etiquette, sizeof etiquette);
    ssize_t n = f < 0 ? -1 : read(f, debut, sizeof debut);
    if (f >= 0) close(f);
    if (n < 0) { dire(ROUGE, "« %s » ne se lit pas : %s.", e->nom, errno == EACCES ? "tu n'as pas les droits" : strerror(errno)); return; }
    entre_guillemets(chemin, cite, sizeof cite);
    int texte = 1, programme = (n > 3 && !memcmp(debut, "\177ELF", 4)) || (n > 1 && !memcmp(debut, "MZ", 2));
    for (ssize_t i = 0; i < n; i++) if (!debut[i]) texte = 0;
    if (programme && (!stat(chemin, &s) && (s.st_mode & 0111))) {          /* un programme : on le lance (un .exe passe par le Portail) */
        lancer(cite);
        dire(VERT, "« %s » est lancé.", e->nom);
    } else if (texte && !programme) {
        if (access("/usr/bin/xedit", X_OK)) { dire(ROUGE, "L'éditeur (xedit) n'est pas sur le disque : « %s » ne peut pas s'ouvrir.", e->nom); return; }
        snprintf(commande, sizeof commande, "/usr/bin/xedit %s", cite);
        lancer(commande);
        dire(VERT, "« %s » s'ouvre dans l'éditeur.", e->nom);
    } else dire(JAUNE, "LexOS n'a pas encore d'application pour ouvrir « %s » (%s).", e->nom, programme ? "programme sans le droit de rouler" : familles[g].dit);
}

/* Un nom libre dans `dossier` : « photo (2).png », « photo (3).png »... */
static void nom_libre(const char *dossier, const char *nom, char *but) {
    const char *point = strrchr(nom, '.');
    struct stat s;
    if (!point || point == nom) point = nom + strlen(nom);
    for (int n = 2; n < 1000; n++) {
        char essai[300];
        snprintf(essai, sizeof essai, "%.*s (%d)%.40s", (int)(point - nom > 200 ? 200 : point - nom), nom, n, point);
        joindre(but, dossier, essai);
        if (lstat(but, &s)) return;
    }
}

/* Lance le processus de travail : copier (et, coupe d'un disque a l'autre, effacer la source ensuite) */
static void travailler(const char *de, const char *vers, int coupe) {
    int tube[2];
    if (pipe(tube)) { dire(ROUGE, "La copie ne peut pas partir : %s.", strerror(errno)); return; }
    travail = fork();
    if (travail < 0) { close(tube[0]); close(tube[1]); travail = 0; dire(ROUGE, "La copie ne peut pas partir : %s.", strerror(errno)); return; }
    if (travail == 0) {
        char message[400] = "";
        close(tube[0]);
        close(ConnectionNumber(d));
        if (copier_arbre(de, vers)) snprintf(message, sizeof message, "%s", errno == EACCES || errno == EPERM ? "tu n'as pas les droits" : errno == ENOSPC ? "le disque est plein" : strerror(errno));
        else if (coupe && effacer_arbre(de)) snprintf(message, sizeof message, "la copie est faite, mais l'ancien reste en place");
        if (message[0] && write(tube[1], message, strlen(message)) < 0) _exit(2);
        _exit(message[0] ? 1 : 0);
    }
    close(tube[1]);
    tube_travail = tube[0];
    travail_coupe = coupe;
    snprintf(travail_nom, sizeof travail_nom, "%s", base(vers));
    dire(JAUNE, coupe ? "Déplacement de « %s »…" : "Copie de « %s »…", base(de));
}

static void fin_travail(void) {
    char message[400];
    int code = 0;
    if (travail <= 0 || waitpid(travail, &code, WNOHANG) != travail) return;
    ssize_t n = read(tube_travail, message, sizeof message - 1);
    close(tube_travail);
    tube_travail = -1;
    travail = 0;
    message[n > 0 ? n : 0] = 0;
    relire(travail_nom);
    if (WIFEXITED(code) && WEXITSTATUS(code) == 0) {
        dire(VERT, travail_coupe ? "« %s » déplacé ici." : "« %s » copié ici.", travail_nom);
        if (travail_coupe) presse[0] = 0;
    } else dire(ROUGE, "%s de « %s » : %s.", travail_coupe ? "Déplacement" : "Copie", travail_nom, message[0] ? message : "arrêtée en chemin");
    voir_choisi();
    tout_dessiner();
}

/* Coller dans le dossier courant. `quoi` : 0 on demande s'il le faut, 1 remplacer (l'ancien va a la corbeille), 2 garder les deux. */
static void coller(int quoi) {
    char but[LONG], pourquoi[400];
    struct stat s;
    size_t n = strlen(presse);
    if (!presse[0] || travail > 0) return;
    if (lstat(presse, &s)) { dire(ROUGE, "« %s » n'existe plus.", base(presse)); presse[0] = 0; return; }
    joindre(but, ici, base(presse));
    if (!strncmp(ici, presse, n) && (ici[n] == '/' || !ici[n])) { dire(JAUNE, "Un dossier ne peut pas aller dans lui-même."); return; }
    if (!strcmp(but, presse)) {
        if (presse_coupe) { dire(SECOND, "« %s » est déjà ici.", base(presse)); return; }
        quoi = 2;
    }
    if (!lstat(but, &s)) {
        if (quoi == 0) {
            ouvrir_dialogue(D_REMPLACER, "Le nom existe déjà", "Garder les deux", "Remplacer", "Annuler");
            ligne_dialogue("« %s » existe déjà dans ce dossier.", base(presse));
            ligne_dialogue("Remplacer met l'ancien à la corbeille.");
            return;
        }
        if (quoi == 1 && jeter(but, pourquoi, sizeof pourquoi)) { dire(ROUGE, "%s", pourquoi); return; }
        if (quoi == 2) nom_libre(ici, base(presse), but);
    }
    if (presse_coupe && !rename(presse, but)) {
        presse[0] = 0;
        relire(base(but));
        dire(VERT, "« %s » déplacé ici.", base(but));
        voir_choisi();
        return;
    }
    if (presse_coupe && errno != EXDEV) { dire(ROUGE, "Déplacement de « %s » : %s.", base(presse), errno == EACCES || errno == EPERM ? "tu n'as pas les droits" : strerror(errno)); return; }
    travailler(presse, but, presse_coupe);
}

static void proprietes(struct element *e) {
    char chemin[LONG], droits[11] = "----------", qui[64], etiquette[12];
    struct stat s;
    chemin_de(e, chemin);
    if (lstat(chemin, &s)) { dire(ROUGE, "%s : %s.", chemin, strerror(errno)); return; }
    int f = famille_de(e->nom, e->dossier, etiquette, sizeof etiquette);
    droits[0] = S_ISDIR(s.st_mode) ? 'd' : S_ISLNK(s.st_mode) ? 'l' : '-';
    for (int i = 0; i < 9; i++) if (s.st_mode & (0400 >> i)) droits[i + 1] = "rwx"[i % 3];
    snprintf(qui, sizeof qui, "%u", (unsigned)s.st_uid);
    char *comptes = lire_fichier("/etc/passwd"), *suite_ = NULL;         /* le nom du proprietaire */
    for (char *l = comptes ? strtok_r(comptes, "\n", &suite_) : NULL; l; l = strtok_r(NULL, "\n", &suite_)) {
        char nom[48];
        unsigned uid;
        if (sscanf(l, "%47[^:]:%*[^:]:%u", nom, &uid) == 2 && uid == s.st_uid) snprintf(qui, sizeof qui, "%s", nom);
    }
    free(comptes);
    ouvrir_dialogue(D_PROPRIETES, "Propriétés", "Fermer", NULL, NULL);
    ligne_dialogue("Nom : %s", e->nom);
    ligne_dialogue("Type : %s%s%s", S_ISLNK(s.st_mode) ? "Lien vers " : "", familles[f].dit, etiquette[0] && !e->dossier ? " " : "");
    if (etiquette[0] && !e->dossier) { size_t n = strlen(dialogue.lignes[1]); snprintf(dialogue.lignes[1] + n, sizeof dialogue.lignes[1] - n, "%s", etiquette); }
    ligne_dialogue("Chemin : %s", en_corbeille() ? (e->origine[0] ? e->origine : "inconnu") : chemin);
    if (e->dossier) {
        int n = 0;
        DIR *dos = opendir(chemin);
        struct dirent *el;
        while (dos && (el = readdir(dos))) if (strcmp(el->d_name, ".") && strcmp(el->d_name, "..")) n++;
        if (dos) { closedir(dos); ligne_dialogue("Contenu : %d élément%s", n, n > 1 ? "s" : ""); } else ligne_dialogue("Contenu : illisible");
    } else ligne_dialogue("Taille : %s (%lld octets)", taille_lisible((long long)s.st_size), (long long)s.st_size);
    ligne_dialogue("Modifié : %s", date_lisible(s.st_mtime));
    if (en_corbeille() && e->jete[0]) ligne_dialogue("Jeté le : %s", e->jete);
    ligne_dialogue("Droits : %s", droits);
    ligne_dialogue("Propriétaire : %s · groupe %u", qui, (unsigned)s.st_gid);
    if (!en_corbeille()) ligne_dialogue("Écriture permise : %s", access(chemin, W_OK) ? "non" : "oui");
}

static void agir(int action, int numero) {
    struct element *e = le_choisi();
    char chemin[LONG], pourquoi[400];
    if (e) chemin_de(e, chemin);
    if (action >= A_OUVRIR && action != A_NOUVEAU && action != A_COLLER && action != A_VIDER && !e) { dire(JAUNE, "Choisis d'abord un élément."); return; }
    switch (action) {
    case A_RETOUR:
        if (nb_histoire) { char *c = histoire[--nb_histoire]; aller(c, 0); free(c); }
        break;
    case A_PARENT:
        if (en_corbeille()) break;
        if (!strcmp(ici, "/")) { dire(SECOND, "Tu es tout en haut : il n'y a pas de dossier au-dessus."); break; }
        snprintf(chemin, sizeof chemin, "%s", ici);
        snprintf(pourquoi, sizeof pourquoi, "%.255s", base(ici));
        *strrchr(chemin, '/') = 0;
        if (aller(chemin[0] ? chemin : "/", 1)) { relire(pourquoi); voir_choisi(); }
        break;
    case A_VUE: en_icones = !en_icones; defile = 0; voir_choisi(); break;
    case A_USUEL: aller(boutons[numero].chemin, 1); break;
    case A_OUVRIR: ouvrir(e); break;
    case A_NOUVEAU:
        if (en_corbeille()) break;
        ouvrir_dialogue(D_NOUVEAU, "Nouveau dossier", "Créer", "Annuler", NULL);
        ligne_dialogue("Nom du dossier :");
        dialogue.avec_champ = 1;
        break;
    case A_RENOMMER:
        ouvrir_dialogue(D_RENOMMER, "Renommer", "Renommer", "Annuler", NULL);
        ligne_dialogue("Nouveau nom :");
        dialogue.avec_champ = 1;
        snprintf(dialogue.champ, sizeof dialogue.champ, "%s", e->nom);
        snprintf(dialogue.sujet, sizeof dialogue.sujet, "%s", e->nom);
        break;
    case A_COPIER: case A_COUPER:
        snprintf(presse, sizeof presse, "%s", chemin);
        presse_coupe = action == A_COUPER;
        dire(SECOND, presse_coupe ? "« %s » est prêt à être déplacé : va dans un dossier, puis « Coller ici »." : "« %s » est prêt à être copié : va dans un dossier, puis « Coller ici ».", e->nom);
        break;
    case A_COLLER:
        if (!presse[0]) dire(JAUNE, "Rien à coller : copie ou coupe d'abord un élément."); else coller(0);
        break;
    case A_PROPRIETES: proprietes(e); break;
    case A_CORBEILLE:
        ouvrir_dialogue(D_JETER, "Mettre à la corbeille", "Mettre à la corbeille", "Annuler", NULL);
        ligne_dialogue("Mettre « %s » à la corbeille ?", e->nom);
        ligne_dialogue("Il reste là tant que tu ne vides pas la corbeille.");
        snprintf(dialogue.sujet, sizeof dialogue.sujet, "%s", e->nom);
        break;
    case A_RESTAURER:
        if (restaurer(e, pourquoi, sizeof pourquoi)) dire(ROUGE, "%s", pourquoi);
        else { snprintf(chemin, sizeof chemin, "%s", e->origine); relire(""); dire(VERT, "« %s » est revenu à sa place.", chemin); }
        break;
    case A_VIDER:
        if (!nb_elements) break;
        ouvrir_dialogue(D_VIDER, "Vider la corbeille", "Annuler", "Tout effacer", NULL);
        ligne_dialogue(nb_elements > 1 ? "Effacer pour de bon les %d éléments de la corbeille ?" : "Effacer pour de bon l'élément de la corbeille ?", nb_elements);
        ligne_dialogue("C'est la seule chose qu'on ne peut pas défaire.");
        break;
    }
}

/* Le bouton `i` d'une boite de dialogue (Entree : le premier ; Echap : le dernier) */
static void repondre(int i) {
    char a[LONG], b[LONG], pourquoi[400], nom[256];
    int genre = dialogue.genre;
    snprintf(nom, sizeof nom, "%s", nettoyer(dialogue.champ));
    snprintf(a, sizeof a, "%s", dialogue.sujet);
    if ((genre == D_NOUVEAU || genre == D_RENOMMER) && i == 0 && !nom_valable(nom)) return;      /* la boite reste, l'etat dit pourquoi */
    fermer_dialogue();
    switch (genre) {
    case D_NOUVEAU:
        if (i) break;
        joindre(b, ici, nom);
        if (!mkdir(b, 0755)) { relire(nom); dire(VERT, "Dossier « %s » créé.", nom); voir_choisi(); }
        else dire(ROUGE, errno == EEXIST ? "« %s » existe déjà dans ce dossier." : errno == EACCES || errno == EPERM ? "Création refusée : tu n'as pas le droit d'écrire ici."
                  : "« %s » ne se crée pas.", nom);
        break;
    case D_RENOMMER: {
        struct stat s;
        if (i || !strcmp(nom, a)) break;
        joindre(b, ici, nom);
        snprintf(pourquoi, sizeof pourquoi, "%.255s", a);
        joindre(a, ici, pourquoi);
        if (!lstat(b, &s)) dire(ROUGE, "« %s » existe déjà dans ce dossier.", nom);
        else if (rename(a, b)) dire(ROUGE, errno == EACCES || errno == EPERM ? "Renommage refusé : tu n'as pas les droits." : "« %s » ne se renomme pas.", pourquoi);
        else { relire(nom); dire(VERT, "« %s » renommé en « %s ».", pourquoi, nom); voir_choisi(); }
        break;
    }
    case D_JETER:
        if (i) break;
        joindre(b, ici, a);
        if (jeter(b, pourquoi, sizeof pourquoi)) dire(ROUGE, "%s", pourquoi);
        else { int avant = choisi; relire(""); choisi = avant < nb_montres ? avant : nb_montres - 1; dire(VERT, "« %s » mis à la corbeille.", a); }
        break;
    case D_REMPLACER:
        if (i == 2) dire(SECOND, "Rien n'a été remplacé."); else coller(i == 0 ? 2 : 1);
        break;
    case D_VIDER: {
        if (i != 1) break;
        int mal = 0, n = nb_elements;
        dossier_corbeille(pourquoi, "info");
        for (int k = 0; k < nb_elements; k++) {
            char fiche[LONG + 300];
            joindre(b, vrai_dossier(), elements[k].nom);
            mal |= effacer_arbre(b);
            snprintf(fiche, sizeof fiche, "%s/%s.trashinfo", pourquoi, elements[k].nom);
            unlink(fiche);
        }
        relire("");
        if (mal) dire(ROUGE, "La corbeille n'a pas pu être vidée au complet : il reste %d élément%s.", nb_elements, nb_elements > 1 ? "s" : "");
        else dire(VERT, "La corbeille est vide : %d élément%s effacé%s.", n, n > 1 ? "s" : "", n > 1 ? "s" : "");
        break;
    }
    }
}

/* ---------- le clavier et la souris ---------- */

static void choisir(int i) {
    if (i < 0 || i >= nb_montres) return;
    choisi = i;
    voir_choisi();
}

static void clavier(XKeyEvent *ev) {
    char lettres[8];
    KeySym k;
    int n = XLookupString(ev, lettres, sizeof lettres, &k, NULL), ctrl = ev->state & ControlMask;
    if (dialogue.genre) {
        if (k == XK_Escape) repondre(dialogue.genre == D_VIDER ? 0 : dialogue.nb_choix - 1);
        else if (k == XK_Return || k == XK_KP_Enter) repondre(0);
        else if (dialogue.avec_champ) taper(dialogue.champ, sizeof dialogue.champ, k, lettres, n, ev->state);
        return;
    }
    if (saisie == CHEMIN) {
        if (k == XK_Escape) saisie = RIEN;
        else if (k == XK_Return || k == XK_KP_Enter) { if (aller(nettoyer(chemin_tape), 1)) saisie = RIEN; }
        else taper(chemin_tape, sizeof chemin_tape, k, lettres, n, ev->state);
        return;
    }
    if (saisie == CHERCHE && k != XK_Down && k != XK_Up && k != XK_Return && k != XK_KP_Enter) {
        if (k == XK_Escape) { cherche[0] = 0; saisie = RIEN; filtrer(); compter(); }
        else if (taper(cherche, sizeof cherche, k, lettres, n, ev->state)) {
            filtrer();
            choisi = nb_montres ? 0 : -1;
            defile = 0;
            if (cherche[0]) dire(SECOND, "%d résultat%s pour « %s » dans ce dossier.", nb_montres, nb_montres > 1 ? "s" : "", cherche); else compter();
        }
        return;
    }
    int par_rang = en_icones && (z_liste.l - 16) / L_CASE > 0 ? (z_liste.l - 16) / L_CASE : 1, page = (place_liste() / (en_icones ? H_CASE : H_LIGNE) > 0 ? place_liste() / (en_icones ? H_CASE : H_LIGNE) : 1) * par_rang;
    if (k == XK_Down) choisir(choisi < 0 ? 0 : choisi + par_rang < nb_montres ? choisi + par_rang : choisi);
    else if (k == XK_Up) choisir(choisi < 0 ? 0 : choisi - par_rang >= 0 ? choisi - par_rang : choisi);
    else if (k == XK_Right && en_icones) choisir(choisi + 1);
    else if (k == XK_Left && en_icones && !(ev->state & Mod1Mask)) choisir(choisi < 0 ? 0 : choisi - 1);
    else if (k == XK_Left && (ev->state & Mod1Mask)) agir(A_RETOUR, 0);
    else if (k == XK_Home) choisir(0);
    else if (k == XK_End) choisir(nb_montres - 1);
    else if (k == XK_Next) choisir((choisi < 0 ? 0 : choisi) + page < nb_montres ? (choisi < 0 ? 0 : choisi) + page : nb_montres - 1);
    else if (k == XK_Prior) choisir(choisi - page > 0 ? choisi - page : 0);
    else if (k == XK_Return || k == XK_KP_Enter) { saisie = RIEN; agir(en_corbeille() ? A_PROPRIETES : A_OUVRIR, 0); }
    else if (k == XK_BackSpace) agir(A_PARENT, 0);
    else if (k == XK_Delete || k == XK_KP_Delete) { if (!en_corbeille()) agir(A_CORBEILLE, 0); }
    else if (k == XK_F2) { if (!en_corbeille()) agir(A_RENOMMER, 0); }
    else if (k == XK_F5) { relire(NULL); compter(); }
    else if (k == XK_Escape) { if (cherche[0]) { cherche[0] = 0; filtrer(); compter(); } }
    else if (ctrl && (k == XK_c || k == XK_C)) { if (!en_corbeille()) agir(A_COPIER, 0); }
    else if (ctrl && (k == XK_x || k == XK_X)) { if (!en_corbeille()) agir(A_COUPER, 0); }
    else if (ctrl && (k == XK_v || k == XK_V)) { if (!en_corbeille()) agir(A_COLLER, 0); }
    else if (ctrl && (k == XK_l || k == XK_L) && !en_corbeille()) { saisie = CHEMIN; snprintf(chemin_tape, sizeof chemin_tape, "%s", ici); }
    else if (ctrl && (k == XK_f || k == XK_F)) saisie = CHERCHE;
    else if (ctrl && (k == XK_h || k == XK_H)) { caches = !caches; relire(NULL); compter(); }
    else if (ctrl && (k == XK_n || k == XK_N)) agir(A_NOUVEAU, 0);
    else if (n == 1 && (unsigned char)lettres[0] > ' ' && !ctrl && !(ev->state & Mod1Mask)) {          /* une lettre : le prochain nom qui commence par elle */
        char nom[256], l[4] = { lettres[0], 0 }, bas[8];
        simplifier(l, bas, sizeof bas);
        for (int i = 1; i <= nb_montres; i++) {
            int j = ((choisi < 0 ? -1 : choisi) + i) % nb_montres;
            simplifier(elements[montres[j]].nom, nom, sizeof nom);
            if (nom[0] == bas[0]) { choisir(j); break; }
        }
    }
}

static int element_sous(int x, int y) {
    if (!dans((struct zone){ z_liste.x + 1, haut_liste(), z_liste.l - 12, place_liste() }, x, y)) return -1;
    for (int i = 0; i < nb_montres; i++) if (dans(case_de(i), x, y)) return i;
    return -1;
}

static void defiler(int de) {
    defile += de;
    if (defile > fin_defile()) defile = fin_defile();
    if (defile < 0) defile = 0;
}

static void clic(XButtonEvent *ev) {
    if (dialogue.genre) {
        if (ev->button != Button1) return;
        for (int i = 0; i < dialogue.nb_choix; i++) if (dans(dialogue.z_choix[i], ev->x, ev->y)) { repondre(i); return; }
        return;
    }
    if (ev->button == Button4 || ev->button == Button5) { defiler((ev->button == Button5 ? 3 : -3) * H_LIGNE); return; }
    if (ev->button != Button1) return;
    saisie = RIEN;
    for (int i = 0; i < nb_boutons; i++)
        if (dans(boutons[i].z, ev->x, ev->y)) {
            if (boutons[i].eteint) dire(JAUNE, boutons[i].action == A_COLLER ? "Rien à coller : copie ou coupe d'abord un élément." : boutons[i].action == A_RETOUR ? "Pas de dossier d'avant."
                                        : boutons[i].action == A_VIDER ? "La corbeille est déjà vide." : boutons[i].action == A_PARENT ? "Pas de dossier au-dessus." : "Choisis d'abord un élément.");
            else agir(boutons[i].action, i);
            return;
        }
    if (dans(z_chemin, ev->x, ev->y) && !en_corbeille()) { saisie = CHEMIN; snprintf(chemin_tape, sizeof chemin_tape, "%s", ici); return; }
    if (dans(z_cherche, ev->x, ev->y)) { saisie = CHERCHE; return; }
    struct zone b = barre_defile();
    if (b.h && ev->x >= b.x - 4 && ev->x < z_liste.x + z_liste.l && ev->y >= haut_liste() && ev->y < haut_liste() + place_liste()) {
        if (ev->y < b.y) defiler(-place_liste()); else if (ev->y >= b.y + b.h) defiler(place_liste()); else tire_barre = ev->y - b.y;
        return;
    }
    int i = element_sous(ev->x, ev->y);
    if (i < 0) { if (dans(z_liste, ev->x, ev->y)) choisi = -1; return; }
    int deux = i == dernier_choisi && ev->time - dernier_clic < 450;
    choisi = i;
    dernier_choisi = deux ? -1 : i;
    dernier_clic = ev->time;
    if (deux) agir(en_corbeille() ? A_PROPRIETES : A_OUVRIR, 0);
}

static void bouger(int x, int y) {
    int sur = -1;
    if (tire_barre >= 0) {
        struct zone b = barre_defile();
        int course = place_liste() - b.h;
        if (course > 0) defile = (y - tire_barre - haut_liste()) * fin_defile() / course;
        defiler(0);
        tout_dessiner();
        return;
    }
    for (int i = 0; i < nb_boutons; i++) if (dans(boutons[i].z, x, y)) sur = i;
    if (sur != survol) { survol = sur; tout_dessiner(); }
}

/* ---------- le depart ---------- */

static XftFont *police(const char *nom, int gras, double points) {
    XftFont *f = XftFontOpen(d, ecran, XFT_FAMILY, XftTypeString, nom, XFT_WEIGHT, XftTypeInteger, gras ? XFT_WEIGHT_BOLD : XFT_WEIGHT_MEDIUM,
                             XFT_PIXEL_SIZE, XftTypeDouble, points, NULL);
    if (!f) { fprintf(stderr, "lexos-fichiers : aucune police\n"); exit(1); }
    return f;
}

static int erreur_x(Display *dd, XErrorEvent *e) { (void)dd; (void)e; return 0; }

static void nouvelle_image(void) {
    if (image) XFreePixmap(d, image);
    image = XCreatePixmap(d, fen, (unsigned)largeur, (unsigned)hauteur, (unsigned)DefaultDepth(d, ecran));
    if (dessin) XftDrawChange(dessin, image);
    else dessin = XftDrawCreate(d, image, DefaultVisual(d, ecran), DefaultColormap(d, ecran));
}

int main(int argc, char **argv) {
    const char *depart = getenv("HOME");
    if (argc > 2 || (argc == 2 && argv[1][0] == '-' && strcmp(argv[1], "--corbeille"))) { fprintf(stderr, "Usage : lexos-fichiers [dossier | --corbeille]\n"); return 2; }
    snprintf(maison, sizeof maison, "%s", depart && depart[0] == '/' ? depart : "/root");
    if (strlen(maison) > 1 && maison[strlen(maison) - 1] == '/') maison[strlen(maison) - 1] = 0;
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "lexos-fichiers : pas de serveur X (DISPLAY ?)\n"); return 1; }
    XSetErrorHandler(erreur_x);
    fcntl(ConnectionNumber(d), F_SETFD, FD_CLOEXEC);
    ecran = DefaultScreen(d);
    f_titre = police("DejaVu Sans", 1, 21);
    f_texte = police("DejaVu Sans", 0, 13);
    f_gras = police("DejaVu Sans", 1, 13);
    f_petit = police("DejaVu Sans", 0, 12);
    f_bande[0] = police("DejaVu Sans", 1, 9);
    f_bande[1] = police("DejaVu Sans", 1, 7.5);
    f_bande[2] = police("DejaVu Sans", 1, 6);

    int mini = 2 * MARGE + 7 * 6;           /* assez large pour les huit boutons du bas */
    static const char *const bas[] = { "Ouvrir", "Nouveau dossier", "Renommer", "Copier", "Couper", "Coller ici", "Propriétés", "Mettre à la corbeille" };
    for (int i = 0; i < 8; i++) mini += mesurer(f_texte, bas[i]) + 22;
    if (largeur < mini) largeur = mini;
    if (largeur > DisplayWidth(d, ecran) - 90) largeur = DisplayWidth(d, ecran) - 90;
    if (hauteur > DisplayHeight(d, ecran) - 60) hauteur = DisplayHeight(d, ecran) - 60;

    XSetWindowAttributes sa = { 0 };
    XClassHint classe = { (char *)"lexos-fichiers", (char *)"LexosFichiers" };
    XSizeHints t = { 0 };
    Atom fermer = XInternAtom(d, "WM_DELETE_WINDOW", False), nom_net = XInternAtom(d, "_NET_WM_NAME", False);
    sa.background_pixel = couleur(d, FOND);
    sa.event_mask = ExposureMask | StructureNotifyMask | KeyPressMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | LeaveWindowMask;
    sa.cursor = XCreateFontCursor(d, XC_left_ptr);
    fen = XCreateWindow(d, RootWindow(d, ecran), 0, 0, (unsigned)largeur, (unsigned)hauteur, 0, CopyFromParent, InputOutput, CopyFromParent,
                        CWBackPixel | CWEventMask | CWCursor, &sa);
    t.flags = PMinSize;
    t.min_width = mini < largeur ? mini : largeur; t.min_height = 380;
    XSetWMNormalHints(d, fen, &t);
    XSetClassHint(d, fen, &classe);
    XStoreName(d, fen, NOM);
    XChangeProperty(d, fen, nom_net, XInternAtom(d, "UTF8_STRING", False), 8, PropModeReplace, (const unsigned char *)NOM, (int)strlen(NOM));
    XSetWMProtocols(d, fen, &fermer, 1);
    gc = XCreateGC(d, fen, 0, NULL);
    gc_icone = XCreateGC(d, fen, 0, NULL);
    XSetGraphicsExposures(d, gc, False);
    nouvelle_image();

    strcpy(ici, "/");
    if (argc == 2 && !strcmp(argv[1], "--corbeille")) aller(CORBEILLE, 0);
    else if (!aller(argc == 2 ? argv[1] : maison, 0) && !aller(maison, 0)) aller("/", 0);
    tout_dessiner();
    XMapWindow(d, fen);

    for (;;) {
        int change = 0;
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            switch (e.type) {
            case Expose: if (!e.xexpose.count) montrer(); break;
            case ConfigureNotify:
                if (e.xconfigure.width == largeur && e.xconfigure.height == hauteur) break;
                largeur = e.xconfigure.width; hauteur = e.xconfigure.height;
                nouvelle_image();
                change = 1;
                break;
            case KeyPress: clavier(&e.xkey); change = 1; break;
            case ButtonPress: clic(&e.xbutton); change = 1; break;
            case ButtonRelease: if (tire_barre >= 0) { tire_barre = -1; change = 1; } break;
            case MotionNotify:
                while (XCheckTypedWindowEvent(d, fen, MotionNotify, &e)) { }
                bouger(e.xmotion.x, e.xmotion.y);
                break;
            case LeaveNotify: if (survol >= 0 && tire_barre < 0) { survol = -1; change = 1; } break;
            case ClientMessage: if ((Atom)e.xclient.data.l[0] == fermer) { XCloseDisplay(d); return 0; } break;
            }
        }
        if (change) tout_dessiner();
        fin_travail();
        struct stat s;                      /* le dossier a change sans nous (un autre programme) : on le relit */
        if (!dialogue.genre && travail <= 0 && !stat(vrai_dossier(), &s) && s.st_mtime != vu_le) {
            int etait = nb_elements;
            relire(NULL);
            if (!strcmp(teinte_etat, SECOND) && etait != nb_elements && !cherche[0]) compter();
            tout_dessiner();
        }
        XFlush(d);
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        poll(&p, 1, travail > 0 ? 150 : 1500);
    }
}
