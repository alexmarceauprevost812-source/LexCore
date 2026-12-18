/* LexCore - console : tout ce qui est ecrit va a l'ecran VGA ET au port serie.
 * Le port serie permet de tester le noyau sans ecran (QEMU -serial stdio). */
#include <stdarg.h>
#include "console.h"
#include "io.h"

#define LARGEUR 80
#define HAUTEUR 25
#define COM1    0x3F8

static volatile uint16_t *const vga = (uint16_t *)0xB8000;
static int col, lig;
static uint8_t attr = GRIS_CLAIR | (NOIR << 4);

static void serie_init(void) {
    outb(COM1 + 1, 0x00);  /* pas d'interruptions */
    outb(COM1 + 3, 0x80);  /* DLAB */
    outb(COM1 + 0, 0x01);  /* 115200 bauds */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);  /* 8 bits, sans parite, 1 stop */
    outb(COM1 + 2, 0xC7);  /* FIFO */
    outb(COM1 + 4, 0x0B);
}

static void serie_putc(char c) {
    if (c == '\n') serie_putc('\r');
    for (int i = 0; i < 100000 && !(inb(COM1 + 5) & 0x20); i++) { }
    outb(COM1, (uint8_t)c);
}

static void curseur_maj(void) {
    uint16_t pos = (uint16_t)(lig * LARGEUR + col);
    outb(0x3D4, 14); outb(0x3D5, (uint8_t)(pos >> 8));
    outb(0x3D4, 15); outb(0x3D5, (uint8_t)pos);
}

static void defiler(void) {
    for (int i = 0; i < (HAUTEUR - 1) * LARGEUR; i++) vga[i] = vga[i + LARGEUR];
    for (int i = 0; i < LARGEUR; i++) vga[(HAUTEUR - 1) * LARGEUR + i] = (uint16_t)(' ' | attr << 8);
    lig = HAUTEUR - 1;
}

void console_couleur(enum couleur texte, enum couleur fond) {
    attr = (uint8_t)(texte | (fond << 4));
}

void console_effacer(void) {
    for (int i = 0; i < LARGEUR * HAUTEUR; i++) vga[i] = (uint16_t)(' ' | attr << 8);
    col = lig = 0;
    curseur_maj();
}

void console_init(void) {
    serie_init();
    console_effacer();
}

void console_ecrire_a(int x, int y, const char *s, enum couleur texte, enum couleur fond) {
    uint8_t a = (uint8_t)(texte | (fond << 4));
    for (; *s && x < LARGEUR; s++, x++) vga[y * LARGEUR + x] = (uint16_t)((uint8_t)*s | a << 8);
}

void kputc(char c) {
    uint32_t f = irq_couper();
    serie_putc(c);
    if (c == '\n') { col = 0; lig++; }
    else if (c == '\r') { col = 0; }
    else if (c == '\b') {
        if (col > 0) { col--; vga[lig * LARGEUR + col] = (uint16_t)(' ' | attr << 8); }
    } else {
        vga[lig * LARGEUR + col] = (uint16_t)((uint8_t)c | attr << 8);
        if (++col == LARGEUR) { col = 0; lig++; }
    }
    if (lig == HAUTEUR) defiler();
    curseur_maj();
    irq_restaurer(f);
}

void kputs(const char *s) {
    uint32_t f = irq_couper();
    while (*s) kputc(*s++);
    irq_restaurer(f);
}

static void ecrire_nombre(uint32_t n, unsigned base, int largeur) {
    char tmp[12];
    int i = 0;
    do { tmp[i++] = "0123456789ABCDEF"[n % base]; n /= base; } while (n);
    while (i < largeur) tmp[i++] = '0';
    while (i) kputc(tmp[--i]);
}

/* printf minimal : %s %c %d %u %x %08x %% */
void kprintf(const char *fmt, ...) {
    uint32_t f = irq_couper();                 /* une ligne n'est jamais coupee par une autre tache */
    va_list ap;
    va_start(ap, fmt);
    for (; *fmt; fmt++) {
        if (*fmt != '%') { kputc(*fmt); continue; }
        fmt++;
        int largeur = 0;
        while (*fmt >= '0' && *fmt <= '9') largeur = largeur * 10 + (*fmt++ - '0');
        switch (*fmt) {
        case 's': { const char *s = va_arg(ap, const char *); kputs(s ? s : "(nul)"); break; }
        case 'c': kputc((char)va_arg(ap, int)); break;
        case 'd': { int v = va_arg(ap, int); if (v < 0) { kputc('-'); v = -v; } ecrire_nombre((uint32_t)v, 10, largeur); break; }
        case 'u': ecrire_nombre(va_arg(ap, uint32_t), 10, largeur); break;
        case 'x': ecrire_nombre(va_arg(ap, uint32_t), 16, largeur); break;
        case '%': kputc('%'); break;
        default: kputc('%'); kputc(*fmt); break;
        }
    }
    va_end(ap);
    irq_restaurer(f);
}
