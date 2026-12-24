/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexOS - lexterm : le shell en couleurs du terminal de LexOS (bureau/terminal.sh l'ouvre).
 *   - en haut, une pluie a 45 degres ecrit LEXCORE en orange ;
 *   - l'invite : nom-@-lexcore->, chaque morceau de sa couleur ;
 *   - la ligne se colore pendant qu'on tape, comme dans PowerShell : une commande connue, une
 *     faute (en rouge), les options, les textes, les fichiers... ;
 *   - le tableau des couleurs est /etc/lexos/couleurs.conf ; la commande « couleurs » le
 *     montre et le change ;
 *   - fleches (la ligne, l'histoire), Tab (completer), Ctrl+A E U K W L, Ctrl+C, Ctrl+D.
 * Les commandes elles-memes sont confiees a /bin/sh : tubes, redirections, && et le reste
 * marchent comme d'habitude. Le dossier courant est rendu par le shell apres chaque ligne.
 * Usage : lexterm                      le terminal
 *         lexterm --colorer "ligne"    montre la ligne coloree (pour les essais)
 *         lexterm --banniere           montre LEXCORE sans l'animation */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define CONF      "/etc/lexos/couleurs.conf"
#define WINE_DIR  "/opt/wine/lib/wine/i386-windows"
#define MAX_LIGNE 4096
#define MAX_REGLES 256
#define MAX_HISTOIRE 500

/* ---------- le tableau des couleurs ---------- */

struct regle { char section[16], nom[160], note[80]; int couleur; };
static struct regle regles[MAX_REGLES];
static int nb_regles;
static const char *conf = CONF;

/* Ce qui sert si le fichier manque */
static const struct { const char *section, *nom; int couleur; } defauts[] = {
    { "invite", "nom", 0x39ff14 }, { "invite", "@", 0xb6ff00 }, { "invite", "lexcore", 0xff6a00 }, { "invite", "fleche", 0x5ecbff },
    { "ligne", "commande", 0xffe45c }, { "ligne", "inconnue", 0xff4d4d }, { "ligne", "option", 0xa0a4ad }, { "ligne", "texte", 0x7fe0d0 },
    { "ligne", "variable", 0x39ff14 }, { "ligne", "nombre", 0xffffff }, { "ligne", "operateur", 0x5ecbff }, { "ligne", "commentaire", 0x6a9955 },
    { "ligne", "normal", 0xe8e8ea }, { "fichiers", "dossier", 0x5ecbff }, { "fichiers", "programme", 0x39ff14 }, { "fichiers", "lien", 0xd38cff },
};

static char *nettoyer(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    char *f = s + strlen(s);
    while (f > s && strchr(" \t\r\n", f[-1])) *--f = 0;
    return s;
}

static int lire_couleur(const char *t, int *c) {                /* "#ff6a00" */
    char reste;
    unsigned v;
    if (*t != '#' || strlen(t) != 7 || strspn(t + 1, "0123456789abcdefABCDEF") != 6 || sscanf(t + 1, "%x%c", &v, &reste) != 1) return 0;
    *c = (int)v;
    return 1;
}

static void lire_regles(void) {
    char ligne[512], section[16] = "";
    FILE *f = fopen(conf, "r");
    nb_regles = 0;
    while (f && nb_regles < MAX_REGLES && fgets(ligne, sizeof ligne, f)) {
        char *s = nettoyer(ligne), *c, *note;
        int couleur;
        if (!*s || *s == '#') continue;
        if (*s == '[') { s[strcspn(s, "]")] = 0; snprintf(section, sizeof section, "%.15s", s + 1); continue; }
        if (!(c = strchr(s, '|'))) continue;
        *c++ = 0;
        if ((note = strchr(c, '|'))) *note++ = 0;
        if (!lire_couleur(nettoyer(c), &couleur)) continue;
        struct regle *r = &regles[nb_regles++];
        snprintf(r->section, sizeof r->section, "%s", section);
        snprintf(r->nom, sizeof r->nom, "%s", nettoyer(s));
        snprintf(r->note, sizeof r->note, "%s", note ? nettoyer(note) : "");
        r->couleur = couleur;
    }
    if (f) fclose(f);
}

/* Un des mots de la regle est-il `mot` ? "*.zip *.gz" va avec "a.zip". */
static int va_avec(const char *noms, const char *mot) {
    char copie[160], *suite = NULL;
    snprintf(copie, sizeof copie, "%s", noms);
    for (char *n = strtok_r(copie, " ", &suite); n; n = strtok_r(NULL, " ", &suite)) {
        size_t a = strlen(n), b = strlen(mot);
        if (n[0] == '*' ? b >= a - 1 && !strcasecmp(mot + b - (a - 1), n + 1) : !strcmp(n, mot)) return 1;
    }
    return 0;
}

static const struct regle *trouver_regle(const char *section, const char *mot) {
    for (int i = 0; i < nb_regles; i++)
        if (!strcmp(regles[i].section, section) && va_avec(regles[i].nom, mot)) return &regles[i];
    return NULL;
}

static int couleur(const char *section, const char *nom) {
    const struct regle *r = trouver_regle(section, nom);
    if (r) return r->couleur;
    for (size_t i = 0; i < sizeof defauts / sizeof *defauts; i++)
        if (!strcmp(defauts[i].section, section) && !strcmp(defauts[i].nom, nom)) return defauts[i].couleur;
    return 0xe8e8ea;
}

/* ---------- ecrire en couleurs ---------- */

static char sortie[65536];              /* tout part d'un coup : rien ne clignote */
static size_t nb_sortie;

static void vider(void) {
    size_t fait = 0;
    while (fait < nb_sortie) {
        ssize_t n = write(1, sortie + fait, nb_sortie - fait);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        fait += (size_t)n;
    }
    nb_sortie = 0;
}

static void mettre(const char *t, size_t n) {
    while (n) {
        size_t m = sizeof sortie - nb_sortie;
        if (m > n) m = n;
        memcpy(sortie + nb_sortie, t, m);
        nb_sortie += m; t += m; n -= m;
        if (nb_sortie == sizeof sortie) vider();
    }
}
static void dire(const char *t) { mettre(t, strlen(t)); }
static void teinte(int c) { char t[32]; snprintf(t, sizeof t, "\033[38;2;%d;%d;%dm", c >> 16 & 255, c >> 8 & 255, c & 255); dire(t); }
static void en_couleur(int c, const char *t) { teinte(c); dire(t); dire("\033[0m"); }

/* ---------- la banniere : une pluie a 45 degres qui ecrit LEXCORE ---------- */

#define B_HAUT  7
#define B_LARGE 72
static const char *const lettres[7][5] = {      /* 3 points de large, 5 de haut */
    { "#..", "#..", "#..", "#..", "###" }, { "###", "#..", "##.", "#..", "###" }, { "#.#", "#.#", ".#.", "#.#", "#.#" },
    { "###", "#..", "#..", "#..", "###" }, { "###", "#.#", "#.#", "#.#", "###" }, { "###", "#.#", "##.", "#.#", "#.#" },
    { "###", "#..", "##.", "#..", "###" },
};

/* Une case fait environ deux fois plus haut que large : a 45 degres, une ligne plus bas, c'est deux
 * cases plus a gauche. La pluie tombe a 45 degres ; les lettres penchent de 30, pour se lire. */
static int dans_lettre(int y, int x) {
    static const int penche[5] = { 5, 4, 2, 1, 0 };             /* 1,2 case par ligne : 30 degres */
    int ly = y - 1, lx = ly < 0 || ly > 4 ? -1 : x - penche[ly] - 4;
    if (lx < 0 || lx >= 7 * 8) return 0;
    int n = lx / 8, c = lx % 8;
    return c < 6 && lettres[n][ly][c / 2] == '#';
}

static unsigned hasard(unsigned x) {
    x ^= x >> 15; x *= 0x2c1b3c6du; x ^= x >> 12; x *= 0x297a2d39u; x ^= x >> 15;
    return x;
}

/* L'image t de la pluie ; la derniere (t >= 34) reste a l'ecran. */
static void dessiner_pluie(int t) {
    for (int y = 0; y < B_HAUT; y++) {
        int avant = -1, plein = 0;
        for (int x = 0; x < B_LARGE; x++) {
            unsigned k = (unsigned)(x + 2 * y), h = hasard(k * 7919 + 13);      /* une goutte par diagonale */
            int tete = t - (int)(h % 22), loin = tete - y, c = 0, lettre = 0;
            if (dans_lettre(y, x) && loin >= 0) {
                int bas = (y - 1) * 20;                                         /* du jaune orange au rouge orange */
                lettre = loin < 2 && t < 34 ? 0xfff0d0 : (0xff << 16) | (160 - bas) << 8 | (50 - bas / 2);
                c = (lettre >> 16 & 255) * 7 / 10 << 16 | (lettre >> 8 & 255) * 6 / 10 << 8 | (lettre & 255) / 2;      /* la pluie, plus sombre, sur la lettre pleine */
            } else if (t < 34 && loin >= 0 && loin < 5) c = (190 - 36 * loin) << 16 | (80 - 15 * loin) << 8;
            else if (t >= 34 && hasard(k * 31 + (unsigned)y * 977) % 9 == 0) c = 0x4a1f00;     /* quelques gouttes restent */
            if (lettre != plein) {                              /* la lettre est la couleur du fond de la case */
                char f[32];
                if (lettre) snprintf(f, sizeof f, "\033[48;2;%d;%d;%dm", lettre >> 16 & 255, lettre >> 8 & 255, lettre & 255);
                dire(lettre ? f : "\033[49m");
                plein = lettre;
            }
            if (c != avant) { if (c) teinte(c); avant = c; }
            dire(c ? "╱" : " ");
        }
        dire("\033[0m\033[K\n");
    }
}

static int largeur_ecran(void) {
    struct winsize w;
    return ioctl(1, TIOCGWINSZ, &w) == 0 && w.ws_col > 0 ? w.ws_col : 80;
}

static void banniere(int animer) {
    struct utsname u;
    char t[256];
    if (largeur_ecran() <= B_LARGE) { en_couleur(0xff6a00, "\033[1m╱╱ LEXCORE ╱╱\n"); }
    else {
        dire("\033[?25l");
        for (int i = animer ? 0 : 34; i <= 34; i++) {
            dessiner_pluie(i);
            if (i < 34) { char haut[16]; snprintf(haut, sizeof haut, "\033[%dA", B_HAUT); dire(haut); }
            vider();
            struct pollfd p = { 0, POLLIN, 0 };                 /* une touche passe l'animation, sans se perdre */
            if (i < 34 && poll(&p, 1, 40) > 0) i = 33;
        }
        dire("\033[?25h");
    }
    snprintf(t, sizeof t, "%s %s", uname(&u) == 0 ? u.sysname : "LexCore", uname(&u) == 0 ? u.release : "");
    teinte(0x8d9097); dire(t); dire(" · Terminal LexOS · tape "); en_couleur(0xffe45c, "aide"); teinte(0x8d9097); dire(" ou "); en_couleur(0xffe45c, "couleurs"); dire("\n\n");
    vider();
}

/* ---------- colorer une ligne ---------- */

static const char *const internes[] = { "aide", "cd", "clear", "cls", "couleurs", "dir", "exit", "export", "fichiers", "histoire", "ls", "pluie", "unset", NULL };
static const char *const mots_sh[] = { "if", "then", "else", "elif", "fi", "for", "while", "until", "do", "done", "case", "esac", "echo", "test", "[", "read", "set", "eval",
                                       "exec", "true", "false", "printf", "pwd", "type", "alias", "kill", "wait", "umask", "trap", "shift", "return", "break", "continue", "command", "!", "{", "}", ":", ".", NULL };

static int parmi(const char *const *liste, const char *mot) {
    for (; *liste; liste++) if (!strcmp(*liste, mot)) return 1;
    return 0;
}

static void vrai_chemin(const char *mot, char *but, size_t place) {     /* ~ est le dossier personnel */
    const char *chez = getenv("HOME");
    if (mot[0] == '~' && (mot[1] == '/' || !mot[1]) && chez) snprintf(but, place, "%s%s", chez, mot + 1);
    else snprintf(but, place, "%s", mot);
}

static int commande_existe(const char *mot) {
    static char dernier[256];           /* la meme question revient a chaque touche */
    static int reponse;
    char chemin[1024];
    struct stat s;
    if (parmi(internes, mot) || parmi(mots_sh, mot)) return 1;
    if (strchr(mot, '/')) { vrai_chemin(mot, chemin, sizeof chemin); return stat(chemin, &s) == 0 && S_ISREG(s.st_mode); }
    if (!strcmp(mot, dernier)) return reponse;
    snprintf(dernier, sizeof dernier, "%s", mot);
    reponse = 0;
    for (const char *p = getenv("PATH"); p && *p && !reponse; ) {
        size_t n = strcspn(p, ":");
        snprintf(chemin, sizeof chemin, "%.*s/%s", (int)n, p, mot);
        reponse = stat(chemin, &s) == 0 && S_ISREG(s.st_mode);
        p += n + (p[n] == ':');
    }
    if (strlen(mot) >= sizeof dernier) dernier[0] = 0;
    return reponse;
}

static int couleur_fichier(const char *nom, const struct stat *s) {
    const struct regle *r;
    if (S_ISLNK(s->st_mode)) return couleur("fichiers", "lien");
    if (S_ISDIR(s->st_mode)) return couleur("fichiers", "dossier");
    if ((r = trouver_regle("fichiers", nom))) return r->couleur;
    return s->st_mode & 0111 ? couleur("fichiers", "programme") : couleur("ligne", "normal");
}

static int couleur_mot(const char *brut, int premier) {
    char mot[512], chemin[1024], *base;
    const struct regle *r;
    struct stat s;
    size_t n = 0;
    for (const char *p = brut; *p && n + 1 < sizeof mot; p++) if (!strchr("\"'\\", *p)) mot[n++] = *p;      /* sans les guillemets */
    mot[n] = 0;
    if (premier) {
        base = strrchr(mot, '/');
        if (!commande_existe(mot)) return couleur("ligne", "inconnue");
        if ((r = trouver_regle("commandes", base ? base + 1 : mot))) return r->couleur;
        return couleur("ligne", "commande");
    }
    if (*brut == '"' || *brut == '\'') return couleur("ligne", "texte");
    if (*mot == '-') return couleur("ligne", "option");
    if (*mot && strspn(mot, "0123456789.,") == strlen(mot) && strpbrk(mot, "0123456789")) return couleur("ligne", "nombre");
    vrai_chemin(mot, chemin, sizeof chemin);
    if (*mot && lstat(chemin, &s) == 0) return couleur_fichier(mot, &s);
    if ((r = trouver_regle("fichiers", mot))) return r->couleur;               /* pas encore la : la couleur de sa sorte */
    return couleur("ligne", "normal");
}

/* c[i] : la couleur de l'octet i de la ligne */
static void colorer(const char *l, int *c) {
    int premier = 1;
    size_t i = 0, n = strlen(l);
    while (i < n) {
        size_t d = i;
        if (l[i] == ' ' || l[i] == '\t') { c[i++] = 0xe8e8ea; continue; }
        if (l[i] == '#') { while (i < n) c[i++] = couleur("ligne", "commentaire"); return; }
        if (strchr("|&;()<>", l[i])) {
            int redirection = l[i] == '<' || l[i] == '>', op = couleur("ligne", "operateur");
            while (i < n && strchr("|&;()<>", l[i])) c[i++] = op;
            if (!redirection) premier = 1;
            continue;
        }
        char g = 0;                                             /* un mot, avec ses guillemets */
        while (i < n && (g || !strchr(" \t|&;()<>", l[i]))) {
            if (l[i] == '\\' && g != '\'' && i + 1 < n) { i += 2; continue; }
            if (g) { if (l[i] == g) g = 0; }
            else if (l[i] == '"' || l[i] == '\'') g = l[i];
            i++;
        }
        char mot[512];
        snprintf(mot, sizeof mot, "%.*s", (int)(i - d), l + d);
        size_t v = strspn(mot, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_");
        int affecte = premier && v && mot[v] == '=' && !isdigit((unsigned char)mot[0]);
        int k = affecte ? couleur("ligne", "normal") : couleur_mot(mot, premier && mot[0] != '$'), var = couleur("ligne", "variable");
        if (affecte) for (size_t j = d; j < d + v; j++) c[j] = var;
        for (size_t j = affecte ? d + v : d; j < i; j++) c[j] = k;
        for (size_t j = d; j < i && mot[0] != '\''; j++)        /* $VAR et ${VAR} */
            if (l[j] == '$' && j + 1 < i) {
                c[j++] = var;
                if (l[j] == '{') { while (j < i) { c[j] = var; if (l[j++] == '}') break; } }
                else if (strchr("?$!#*@", l[j])) c[j++] = var;
                else while (j < i && (isalnum((unsigned char)l[j]) || l[j] == '_')) c[j++] = var;
                j--;
            }
        /* apres "sudo", "time", "if"... le mot suivant est encore une commande */
        if (!affecte) premier = premier && (parmi((const char *const[]){ "sudo", "time", "nohup", "exec", "if", "then", "else", "elif", "do", "while", "until", "!", "{", "command", NULL }, mot));
    }
}

static void ecrire_coloree(const char *l) {
    static int c[MAX_LIGNE];
    int avant = -1;
    colorer(l, c);
    for (size_t i = 0; l[i]; i++) {
        if (c[i] != avant) teinte(avant = c[i]);
        mettre(l + i, 1);
    }
    dire("\033[0m");
}

/* ---------- l'editeur de ligne ---------- */

static struct termios normal;
static char ligne[MAX_LIGNE];
static size_t nb, pos;                  /* sa longueur, et le curseur, en octets */
static char *histoire[MAX_HISTOIRE];
static int nb_histoire;
static int rang_curseur;                /* la ligne d'ecran du curseur, sous celle de l'invite */

static const char *nom_affiche(const char *quoi, const char *sinon) {
    for (int i = 0; i < nb_regles; i++)
        if (!strcmp(regles[i].section, "invite") && !strcmp(regles[i].nom, quoi) && regles[i].note[0]) return regles[i].note;
    return sinon;
}

static const char *utilisateur(void) {          /* /etc/passwd, sans la glibc : un programme statique n'a pas ses modules */
    static char nom[64];
    char l[256];
    unsigned uid;
    if (nom[0]) return nom;
    FILE *f = fopen("/etc/passwd", "r");
    while (f && fgets(l, sizeof l, f))
        if (sscanf(l, "%63[^:]:%*[^:]:%u", nom, &uid) == 2 && uid == getuid()) { fclose(f); return nom; }
    if (f) fclose(f);
    return strcpy(nom, getuid() ? "invité" : "root");
}

static int cases(const char *t, size_t n) {     /* combien de cases a l'ecran */
    int c = 0;
    for (size_t i = 0; i < n; i++) c += ((unsigned char)t[i] & 0xC0) != 0x80;
    return c;
}

static int invite(void) {                       /* l'ecrit, et rend sa largeur : nom-@-lexcore-> */
    const char *nom = nom_affiche("nom", utilisateur()), *lex = nom_affiche("lexcore", "lexcore");
    int bleu = couleur("invite", "fleche");
    dire("\033[1m"); teinte(couleur("invite", "nom")); dire(nom);
    teinte(bleu); dire("-"); teinte(couleur("invite", "@")); dire("@"); teinte(bleu); dire("-");
    teinte(couleur("invite", "lexcore")); dire(lex);
    teinte(bleu); dire("->"); dire("\033[0m ");
    return cases(nom, strlen(nom)) + cases(lex, strlen(lex)) + 6;
}

static void aller(int n, char sens) { char t[16]; if (n > 0) { snprintf(t, sizeof t, "\033[%d%c", n, sens); dire(t); } }

static void redessiner(void) {
    int large = largeur_ecran();
    aller(rang_curseur, 'A');
    dire("\r\033[J");
    int debut = invite(), fin = debut + cases(ligne, nb), ici = debut + cases(ligne, pos);
    ecrire_coloree(ligne);
    if (fin % large == 0) dire(" \r\033[K");    /* pile au bord : le terminal attend une lettre de plus pour descendre */
    aller(fin / large - ici / large, 'A');
    dire("\r");
    aller(ici % large, 'C');
    rang_curseur = ici / large;
    vider();
}

static void remplacer(const char *t) { snprintf(ligne, sizeof ligne, "%s", t); nb = pos = strlen(ligne); }

static void inserer(const char *t, size_t n) {
    if (nb + n >= sizeof ligne) return;
    memmove(ligne + pos + n, ligne + pos, nb - pos + 1);
    memcpy(ligne + pos, t, n);
    nb += n; pos += n;
}

static void effacer(size_t de, size_t a) { memmove(ligne + de, ligne + a, nb - a + 1); nb -= a - de; pos = de; }
static size_t avant(size_t p) { if (p) p--; while (p && ((unsigned char)ligne[p] & 0xC0) == 0x80) p--; return p; }
static size_t apres(size_t p) { if (p < nb) p++; while (p < nb && ((unsigned char)ligne[p] & 0xC0) == 0x80) p++; return p; }

/* Tab : le bout de mot commun a tout ce qui convient ; s'il n'avance plus, les choix sont montres. */
static void completer(void) {
    char mot[512], dossier[600] = "", reel[1024], *choix[400], *base;
    int nb_choix = 0;
    size_t d = pos, commun;
    while (d && !strchr(" \t|&;()<>\"'", ligne[d - 1])) d--;
    snprintf(mot, sizeof mot, "%.*s", (int)(pos - d), ligne + d);
    size_t p = d;
    while (p && ligne[p - 1] == ' ') p--;
    int commande = (p == 0 || strchr("|&;(", ligne[p - 1])) && !strchr(mot, '/');
    base = strrchr(mot, '/');
    if (base) { snprintf(dossier, sizeof dossier, "%.*s", (int)(base - mot + 1), mot); base++; } else base = mot;
    char dossiers[4096];
    vrai_chemin(dossier[0] ? dossier : ".", reel, sizeof reel);
    snprintf(dossiers, sizeof dossiers, "%s", commande && getenv("PATH") ? getenv("PATH") : reel);
    size_t n = strlen(base);
    if (commande) for (int i = 0; internes[i]; i++) if (!strncmp(internes[i], base, n) && nb_choix < 400) choix[nb_choix++] = strdup(internes[i]);
    char *suite = NULL;
    for (char *q = commande ? strtok_r(dossiers, ":", &suite) : dossiers; q; q = commande ? strtok_r(NULL, ":", &suite) : NULL) {
        DIR *dir = opendir(q);
        for (struct dirent *e; dir && (e = readdir(dir)) && nb_choix < 400; ) {
            char chemin[5000], nom[300];
            struct stat s;
            int deja = 0;
            if (strncmp(e->d_name, base, n) || (e->d_name[0] == '.' && base[0] != '.') || !strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            snprintf(chemin, sizeof chemin, "%s/%s", q, e->d_name);
            snprintf(nom, sizeof nom, "%s%s", e->d_name, !commande && stat(chemin, &s) == 0 && S_ISDIR(s.st_mode) ? "/" : "");
            for (int i = 0; i < nb_choix; i++) deja |= !strcmp(choix[i], nom);
            if (!deja) choix[nb_choix++] = strdup(nom);
        }
        if (dir) closedir(dir);
    }
    if (!nb_choix) return;
    commun = strlen(choix[0]);
    for (int i = 1; i < nb_choix; i++) { size_t k = 0; while (k < commun && choix[i][k] == choix[0][k]) k++; commun = k; }
    while (commun && ((unsigned char)choix[0][commun] & 0xC0) == 0x80) commun--;
    if (commun > n) {
        for (size_t i = n; i < commun; i++) {                   /* un espace dans un nom : \ devant */
            if (strchr(" '\"\\$&;|()<>*?#", choix[0][i])) inserer("\\", 1);
            inserer(choix[0] + i, 1);
        }
        if (nb_choix == 1 && choix[0][commun - 1] != '/') inserer(" ", 1);
    } else if (nb_choix == 1) { if (choix[0][n ? strlen(choix[0]) - 1 : 0] != '/') inserer(" ", 1); }
    else {
        int large = 0, col;
        for (int i = 0; i < nb_choix; i++) if (cases(choix[i], strlen(choix[i])) > large) large = cases(choix[i], strlen(choix[i]));
        col = largeur_ecran() / (large + 2);
        if (col < 1) col = 1;
        aller(cases(ligne, nb) / largeur_ecran(), 'B');
        dire("\n");
        for (int i = 0; i < nb_choix && i < 100; i++) {
            struct stat s;
            char chemin[1400];
            const struct regle *r = commande ? trouver_regle("commandes", choix[i]) : NULL;
            snprintf(chemin, sizeof chemin, "%s/%s", reel, choix[i]);
            en_couleur(commande ? r ? r->couleur : couleur("ligne", "commande") : lstat(chemin, &s) == 0 ? couleur_fichier(choix[i], &s) : couleur("fichiers", "dossier"), choix[i]);
            for (int k = cases(choix[i], strlen(choix[i])); k < large + 2; k++) dire(" ");
            if (i % col == col - 1 || i == nb_choix - 1 || i == 99) dire("\n");
        }
        if (nb_choix > 100) dire("...\n");
        rang_curseur = 0;
    }
    for (int i = 0; i < nb_choix; i++) free(choix[i]);
}

static int lire_octet(int attente) {
    unsigned char c;
    struct pollfd p = { 0, POLLIN, 0 };
    if (attente >= 0 && poll(&p, 1, attente) <= 0) return -1;
    for (;;) {
        ssize_t n = read(0, &c, 1);
        if (n == 1) return c;
        if (n < 0 && errno == EINTR) { redessiner(); continue; }        /* la fenetre a change de taille */
        return -2;
    }
}

/* Une ligne ; 0 a la fin (Ctrl+D). */
static int lire_ligne(void) {
    int h = nb_histoire;
    char brouillon[MAX_LIGNE] = "";
    ligne[0] = 0;
    nb = pos = 0;
    rang_curseur = 0;
    redessiner();
    for (;;) {
        int c = lire_octet(-1);
        if (c == -2 || (c == 4 && !nb)) { dire("\n"); vider(); return 0; }
        if (c == '\r' || c == '\n') {
            pos = nb;
            redessiner();
            dire("\n");
            vider();
            return 1;
        }
        if (c == 3) { pos = nb; redessiner(); en_couleur(couleur("ligne", "inconnue"), "^C"); dire("\n"); ligne[0] = 0; nb = pos = 0; rang_curseur = 0; }
        else if (c == 12) { dire("\033[2J\033[H"); rang_curseur = 0; }
        else if (c == 1) pos = 0;
        else if (c == 5) pos = nb;
        else if (c == 21) effacer(0, pos);
        else if (c == 11) { ligne[pos] = 0; nb = pos; }
        else if (c == 23) { size_t d = pos; while (d && ligne[d - 1] == ' ') d--; while (d && ligne[d - 1] != ' ') d--; effacer(d, pos); }
        else if (c == 4) { if (pos < nb) effacer(pos, apres(pos)); }
        else if (c == 127 || c == 8) { if (pos) effacer(avant(pos), pos); }
        else if (c == 9) completer();
        else if (c == 27) {
            char s[16];
            int n = 0, k = lire_octet(50);
            if (k != '[' && k != 'O') continue;
            while (n < 15 && (k = lire_octet(50)) >= 0) { s[n++] = (char)k; if (k >= 64) break; }
            s[n] = 0;
            if (!strcmp(s, "D")) pos = avant(pos);
            else if (!strcmp(s, "C")) pos = apres(pos);
            else if (!strcmp(s, "H") || !strcmp(s, "1~")) pos = 0;
            else if (!strcmp(s, "F") || !strcmp(s, "4~")) pos = nb;
            else if (!strcmp(s, "3~")) { if (pos < nb) effacer(pos, apres(pos)); }
            else if (!strcmp(s, "1;5D")) { while (pos && ligne[pos - 1] == ' ') pos--; while (pos && ligne[pos - 1] != ' ') pos--; }
            else if (!strcmp(s, "1;5C")) { while (pos < nb && ligne[pos] == ' ') pos++; while (pos < nb && ligne[pos] != ' ') pos++; }
            else if (!strcmp(s, "A") && h > 0) { if (h == nb_histoire) strcpy(brouillon, ligne); remplacer(histoire[--h]); }
            else if (!strcmp(s, "B") && h < nb_histoire) { h++; remplacer(h == nb_histoire ? brouillon : histoire[h]); }
        } else if (c >= 32) {                                   /* une lettre, en un a quatre octets */
            char t[4] = { (char)c };
            int n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
            for (int i = 1; i < n; i++) { int k = lire_octet(50); if (k < 0) { n = i; break; } t[i] = (char)k; }
            inserer(t, (size_t)n);
            struct pollfd p = { 0, POLLIN, 0 };
            if (poll(&p, 1, 0) > 0) continue;                   /* un texte colle : dessiner une seule fois */
        }
        redessiner();
    }
}

/* ---------- l'histoire ---------- */

static void chemin_histoire(char *t, size_t place) { const char *c = getenv("HOME"); snprintf(t, place, "%s/.lexterm_histoire", c && strcmp(c, "/") ? c : ""); }

static void retenir(const char *t, int ecrire) {
    if (!*t || *t == ' ' || (nb_histoire && !strcmp(histoire[nb_histoire - 1], t))) return;
    if (nb_histoire == MAX_HISTOIRE) { free(histoire[0]); memmove(histoire, histoire + 1, (MAX_HISTOIRE - 1) * sizeof *histoire); nb_histoire--; }
    if ((histoire[nb_histoire] = strdup(t))) nb_histoire++;
    if (!ecrire) return;
    char chemin[1024];
    chemin_histoire(chemin, sizeof chemin);
    int fd = open(chemin, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd < 0) return;
    if (write(fd, t, strlen(t)) < 0 || write(fd, "\n", 1) < 0) { /* disque plein : l'histoire reste en memoire */ }
    close(fd);
}

/* ---------- les commandes d'ici ---------- */

static int par_nom(const struct dirent **a, const struct dirent **b) { return strcasecmp((*a)->d_name, (*b)->d_name); }
static int sans_caches(const struct dirent *e) { return e->d_name[0] != '.'; }

/* detail : comme Get-ChildItem de PowerShell (mode, date, taille, nom) ; sinon, en colonnes */
static int lister(const char *dossier, int detail) {
    struct dirent **l;
    int n = scandir(dossier, &l, sans_caches, par_nom), large = 0, col;
    char chemin[1400], t[128];
    if (n < 0) { snprintf(t, sizeof t, "%.90s : %s\n", dossier, strerror(errno)); en_couleur(couleur("ligne", "inconnue"), t); return 1; }
    for (int i = 0; i < n; i++) if (cases(l[i]->d_name, strlen(l[i]->d_name)) > large) large = cases(l[i]->d_name, strlen(l[i]->d_name));
    col = detail ? 1 : largeur_ecran() / (large + 3);
    if (col < 1) col = 1;
    int rangs = (n + col - 1) / col;
    if (detail) { dire("\n"); en_couleur(0x39ff14, "Mode   Modifié le            Taille  Nom\n"); en_couleur(0x39ff14, "----   ----------            ------  ---\n"); }
    for (int r = 0; r < rangs; r++) {
        for (int c = 0; c < col; c++) {
            int i = c * rangs + r;
            struct stat s = { 0 };
            if (i >= n) continue;
            snprintf(chemin, sizeof chemin, "%s/%s", dossier, l[i]->d_name);
            if (lstat(chemin, &s) != 0) s.st_mode = S_IFREG;
            if (detail) {
                struct tm m = *localtime(&s.st_mtime);
                char taille[32] = "";
                if (S_ISREG(s.st_mode)) snprintf(taille, sizeof taille, "%lld", (long long)s.st_size);
                snprintf(t, sizeof t, "%c%c%c%c   %04d-%02d-%02d  %02d:%02d %11s  ", S_ISDIR(s.st_mode) ? 'd' : S_ISLNK(s.st_mode) ? 'l' : '-',
                         s.st_mode & 0400 ? 'r' : '-', s.st_mode & 0200 ? 'w' : '-', s.st_mode & 0100 ? 'x' : '-',
                         m.tm_year + 1900, m.tm_mon + 1, m.tm_mday, m.tm_hour, m.tm_min, taille);
                teinte(0xa0a4ad); dire(t);
            }
            en_couleur(couleur_fichier(l[i]->d_name, &s), l[i]->d_name);
            if (c + 1 < col) for (int k = cases(l[i]->d_name, strlen(l[i]->d_name)); k < large + 3; k++) dire(" ");
        }
        dire("\n");
    }
    if (detail) dire("\n");
    for (int i = 0; i < n; i++) free(l[i]);
    free(l);
    return 0;
}

/* Change une ligne du tableau (nom, couleur, note) dans sa section ; couleur_ < 0 : l'enlever. Le reste
 * du fichier ne bouge pas. Tout est ecrit a cote, puis mis a sa place d'un coup. */
static int changer_regle(const char *section, const char *nom, int couleur_, const char *note) {
    char neuf[256], l[512], garde[512], neuve[512], ici[16] = "";
    int fait = 0;
    snprintf(neuf, sizeof neuf, "%s.neuf", conf);
    snprintf(neuve, sizeof neuve, "%-24s | #%06x | %s\n", nom, (unsigned)couleur_ & 0xffffff, note);
    FILE *de = fopen(conf, "r"), *vers = fopen(neuf, "w");
    if (!vers) { if (de) fclose(de); return 0; }
    while (de && fgets(l, sizeof l, de)) {
        strcpy(garde, l);
        char *s = nettoyer(l);
        if (*s == '[') {
            if (!fait && couleur_ >= 0 && !strcmp(ici, section)) { fputs(neuve, vers); fait = 1; }       /* la fin de la section */
            s[strcspn(s, "]")] = 0;
            snprintf(ici, sizeof ici, "%.15s", s + 1);
        } else if (*s && *s != '#' && !strcmp(ici, section) && strchr(s, '|')) {
            *strchr(s, '|') = 0;
            if (!strcmp(nettoyer(s), nom)) { if (couleur_ >= 0 && !fait) fputs(neuve, vers); fait = 1; continue; }
        }
        fputs(garde, vers);
        if (!strchr(garde, '\n')) fputc('\n', vers);
    }
    if (!fait && couleur_ >= 0) { if (strcmp(ici, section)) fprintf(vers, "\n[%s]\n", section); fputs(neuve, vers); fait = 1; }
    if (de) fclose(de);
    if (fclose(vers) != 0 || rename(neuf, conf) != 0) { unlink(neuf); return 0; }
    lire_regles();
    return fait;
}

static int montrer_couleurs(void) {
    static const char *const titres[][2] = { { "invite", "L'invite" }, { "ligne", "Ce qu'on tape" }, { "commandes", "Les commandes" }, { "fichiers", "Les fichiers" } };
    char t[320];
    for (int k = 0; k < 4; k++) {
        dire("\n\033[1m"); en_couleur(0xff6a00, titres[k][1]); dire("\n");
        for (int i = 0; i < nb_regles; i++) {
            const struct regle *r = &regles[i];
            if (strcmp(r->section, titres[k][0])) continue;
            dire("  "); en_couleur(r->couleur, "███ ");
            snprintf(t, sizeof t, "#%06x  ", (unsigned)r->couleur); en_couleur(0xa0a4ad, t);
            en_couleur(r->couleur, r->nom);
            for (int c = cases(r->nom, strlen(r->nom)); c < 34; c++) dire(" ");
            dire(" "); en_couleur(0xa0a4ad, r->note); dire("\n");
        }
    }
    dire("\n  "); en_couleur(0xffe45c, "couleurs ajouter"); dire(" commande #rrvvbb note     ");
    en_couleur(0xa0a4ad, "ou *.ext pour une sorte de fichier"); dire("\n  ");
    en_couleur(0xffe45c, "couleurs enlever"); dire(" commande\n  ");
    en_couleur(0xffe45c, "couleurs nom"); dire(" alex                         "); en_couleur(0xa0a4ad, "le nom dans l'invite"); dire("\n\n");
    return 0;
}

static int rater(const char *t) { en_couleur(couleur("ligne", "inconnue"), t); dire("\n"); return 1; }

static int commande_couleurs(int n, char **m) {
    int c;
    if (n == 1) return montrer_couleurs();
    if (!strcmp(m[1], "nom") && n >= 3) {
        if (strlen(m[2]) > 24 || strpbrk(m[2], "|[]#")) return rater("Un nom de 24 lettres au plus, sans | [ ] #");
        return changer_regle("invite", "nom", couleur("invite", "nom"), m[2]) ? 0 : rater("Le tableau ne s'ecrit pas (" CONF ")");
    }
    if (!strcmp(m[1], "ajouter") && n >= 4) {
        char note[80] = "";
        if (!lire_couleur(m[3], &c)) return rater("La couleur s'écrit #rrvvbb, entre guillemets ou non : \"#39ff14\"");
        if (strpbrk(m[2], "|[]#")) return rater("Un nom sans | [ ] #");
        for (int i = 4; i < n; i++) { size_t l = strlen(note); snprintf(note + l, sizeof note - l, "%s%s", l ? " " : "", m[i]); }
        if (!changer_regle(m[2][0] == '*' ? "fichiers" : "commandes", m[2], c, note)) return rater("Le tableau ne s'écrit pas (" CONF ")");
        dire("  "); en_couleur(c, "███ "); en_couleur(c, m[2]); dire("\n");
        return 0;
    }
    if (!strcmp(m[1], "enlever") && n >= 3)
        return changer_regle(m[2][0] == '*' ? "fichiers" : "commandes", m[2], -1, "") ? 0 : rater("Pas de ligne à ce nom, toute seule, dans le tableau");
    return rater("couleurs | couleurs ajouter commande #rrvvbb note | couleurs enlever commande | couleurs nom alex");
}

static int aide(void) {
    static const char *const t[][2] = {
        { "ls, dir", "les fichiers, en colonnes ou en détail" }, { "cd dossier", "changer de dossier (cd - : revenir)" },
        { "couleurs", "le tableau des couleurs, pour le voir et le changer" }, { "histoire", "ce que tu as tapé" },
        { "pluie", "refaire tomber la pluie" }, { "cls", "vider l'écran" }, { "notepad.exe &", "un programme de Wine, sans bloquer le terminal" }, { "exit", "fermer" },
        { "Tab", "finir le mot" }, { "flèches", "bouger, ou reprendre une vieille commande" }, { "Ctrl+C", "arrêter la commande" }, { "Ctrl+L", "vider l'écran" } };
    dire("\n");
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        dire("  "); en_couleur(i < 8 ? 0xffe45c : 0x5ecbff, t[i][0]);
        for (int c = cases(t[i][0], strlen(t[i][0])); c < 18; c++) dire(" ");
        dire(t[i][1]); dire("\n");
    }
    dire("  Toutes les commandes de Linux marchent aussi : cp, mv, grep, vi, top...\n\n");
    return 0;
}

static int changer_dossier(const char *vers) {
    char avant_[4096] = "", ici[4096], reel[1024];
    if (!vers) vers = getenv("HOME") ? getenv("HOME") : "/";
    if (!strcmp(vers, "-")) vers = getenv("OLDPWD") ? getenv("OLDPWD") : ".";
    vrai_chemin(vers, reel, sizeof reel);
    if (!getcwd(avant_, sizeof avant_)) avant_[0] = 0;
    if (chdir(reel) != 0) { char t[1200]; snprintf(t, sizeof t, "cd : %s : %s", reel, strerror(errno)); return rater(t); }
    setenv("OLDPWD", avant_, 1);
    if (getcwd(ici, sizeof ici)) setenv("PWD", ici, 1);
    return 0;
}

/* Le reste : /bin/sh. Sur le descripteur 9, il rend le dossier ou il a fini ("cd x && ls"). */
static int confier_au_shell(const char *l) {
    int tube[2], etat = 0;
    char script[MAX_LIGNE + 160], ici[4096] = "";
    ssize_t n;
    snprintf(script, sizeof script, "ls() { command ls --color=auto \"$@\"; }\n%s\n__c=$?\npwd >&9\nexit $__c", l);
    if (pipe(tube) != 0) return rater(strerror(errno));
    pid_t p = fork();
    if (p < 0) { close(tube[0]); close(tube[1]); return rater(strerror(errno)); }
    if (p == 0) {
        signal(SIGINT, SIG_DFL); signal(SIGQUIT, SIG_DFL); signal(SIGWINCH, SIG_DFL);   /* Ctrl+Z reste ignore : pas de suspension ici */
        close(tube[0]);
        if (tube[1] != 9) { dup2(tube[1], 9); close(tube[1]); }
        execl("/bin/sh", "sh", "-c", script, (char *)NULL);
        _exit(127);
    }
    close(tube[1]);
    while (waitpid(p, &etat, 0) < 0 && errno == EINTR) { }
    fcntl(tube[0], F_SETFL, O_NONBLOCK);        /* un programme laisse en arriere-plan garde le tube ouvert */
    n = read(tube[0], ici, sizeof ici - 1);
    close(tube[0]);
    if (n > 1 && ici[n - 1] == '\n') {
        char la[4096];
        ici[n - 1] = 0;
        if (getcwd(la, sizeof la) && strcmp(la, ici)) changer_dossier(ici);
    }
    if (WIFSIGNALED(etat)) { dire("\n"); return 128 + WTERMSIG(etat); }
    return WEXITSTATUS(etat);
}

/* Coupe une ligne simple en mots ; -1 si elle a besoin du shell (tubes, variables, guillemets...) */
static int couper(char *l, char **m, int max) {
    int n = 0;
    char *suite = NULL;
    if (strpbrk(l, "|&;()<>$`\\\"'?[]")) return -1;
    for (char *t = strtok_r(l, " \t", &suite); t && n < max - 1; t = strtok_r(NULL, " \t", &suite)) m[n++] = t;
    m[n] = NULL;
    return n;
}

static int executer(char *l) {          /* -1 : fermer le terminal */
    static char copie[MAX_LIGNE];
    char *m[64], *g;
    int n;
    l = nettoyer(l);
    if (!*l) return 0;
    snprintf(copie, sizeof copie, "%s", l);
    if (!strncmp(copie, "couleurs ", 9)) for (g = copie; (g = strpbrk(g, "\"'")); ) *g = ' ';     /* "#39ff14" ou #39ff14 */
    n = couper(copie, m, 64);
    if (n < 1) return confier_au_shell(l);
    if (!strcmp(m[0], "exit")) return -1;
    if (!strcmp(m[0], "cd") && n <= 2) return changer_dossier(m[1]);
    if (!strcmp(m[0], "clear") || !strcmp(m[0], "cls")) { dire("\033[2J\033[3J\033[H"); return 0; }
    if (!strcmp(m[0], "couleurs")) return commande_couleurs(n, m);
    if (!strcmp(m[0], "aide")) return aide();
    if (!strcmp(m[0], "pluie")) { banniere(1); return 0; }
    if (!strcmp(m[0], "histoire")) { for (int i = 0; i < nb_histoire; i++) { char t[16]; snprintf(t, sizeof t, "%4d  ", i + 1); en_couleur(0xa0a4ad, t); ecrire_coloree(histoire[i]); dire("\n"); } return 0; }
    if ((!strcmp(m[0], "ls") || !strcmp(m[0], "dir") || !strcmp(m[0], "fichiers")) && n <= 2 && (n == 1 || (m[1][0] != '-' && !strpbrk(m[1], "*")))) {
        char reel[1024];
        struct stat s;
        vrai_chemin(n == 2 ? m[1] : ".", reel, sizeof reel);
        if (stat(reel, &s) != 0 || S_ISDIR(s.st_mode)) return lister(reel, m[0][0] != 'l');
        if (m[0][0] != 'l') return rater("dir et fichiers montrent un dossier");
    }
    if (!strcmp(m[0], "export") && n == 2 && strchr(m[1], '=')) { *strchr(m[1], '=') = 0; return setenv(m[1], m[1] + strlen(m[1]) + 1, 1) ? rater("export NOM=valeur") : 0; }
    if (!strcmp(m[0], "unset") && n == 2) return unsetenv(m[1]) != 0;
    if (n == 1 && strchr(m[0], '=') && m[0][0] != '=' && !strchr(m[0], '/')) { *strchr(m[0], '=') = 0; return setenv(m[0], m[0] + strlen(m[0]) + 1, 1) != 0; }
    return confier_au_shell(l);
}

static void taille_changee(int s) { (void)s; }

int main(int argc, char **argv) {
    char ici[4096], chemin[1024];
    if (getenv("LEXTERM_CONF")) conf = getenv("LEXTERM_CONF");
    const char *path = getenv("PATH");
    char long_[4200];
    snprintf(long_, sizeof long_, "%s", path && *path ? path : "/bin:/usr/bin");
    if (!strstr(long_, WINE_DIR)) strncat(long_, ":" WINE_DIR, sizeof long_ - strlen(long_) - 1);      /* notepad.exe, tout court */
    setenv("PATH", long_, 1);
    lire_regles();
    if (argc == 3 && !strcmp(argv[1], "--colorer")) { snprintf(ligne, sizeof ligne, "%s", argv[2]); ecrire_coloree(ligne); dire("\n"); vider(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--banniere")) { banniere(0); return 0; }
    if (!isatty(0) || tcgetattr(0, &normal) != 0) { fprintf(stderr, "lexterm : il faut un terminal\n"); return 1; }

    signal(SIGINT, SIG_IGN); signal(SIGQUIT, SIG_IGN); signal(SIGTSTP, SIG_IGN);
    struct sigaction sa = { 0 };
    sa.sa_handler = taille_changee;             /* sans SA_RESTART : read rend la main, et on redessine */
    sigaction(SIGWINCH, &sa, NULL);
    struct termios brut = normal;
    brut.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG | IEXTEN);
    brut.c_iflag &= ~(tcflag_t)(IXON | ICRNL | INLCR);
    brut.c_cc[VMIN] = 1; brut.c_cc[VTIME] = 0;

    chemin_histoire(chemin, sizeof chemin);
    FILE *f = fopen(chemin, "r");
    while (f && fgets(ligne, sizeof ligne, f)) retenir(nettoyer(ligne), 0);
    if (f) fclose(f);

    tcsetattr(0, TCSANOW, &brut);
    dire("\033[2J\033[H");
    banniere(1);
    for (;;) {
        char titre[4200];
        time_t debut;
        snprintf(titre, sizeof titre, "\033]0;Terminal LexCore : %s\007", getcwd(ici, sizeof ici) ? ici : "?");
        dire(titre);                            /* le dossier est dans la barre de titre */
        lire_regles();                          /* le tableau a pu changer */
        if (!lire_ligne()) break;
        retenir(ligne, 1);
        tcsetattr(0, TCSADRAIN, &normal);
        debut = time(NULL);
        int code = executer(ligne);
        vider();
        if (tcgetattr(0, &normal) != 0) break;
        normal.c_lflag |= ICANON | ECHO | ISIG;                 /* un programme tue a pu les laisser coupes */
        normal.c_iflag |= ICRNL;
        normal.c_oflag |= OPOST | ONLCR;
        tcsetattr(0, TCSADRAIN, &brut);
        if (code == -1) break;
        dire("\033[0m\033[?25h");
        if (code > 1 || time(NULL) - debut >= 10) {             /* une faute, ou une longue commande : le dire */
            char t[80];
            if (code > 1) { snprintf(t, sizeof t, "[code %d]\n", code); en_couleur(couleur("ligne", "inconnue"), t); }
            else { snprintf(t, sizeof t, "[%ld s]\n", (long)(time(NULL) - debut)); en_couleur(0xa0a4ad, t); }
        }
    }
    tcsetattr(0, TCSADRAIN, &normal);
    return 0;
}
