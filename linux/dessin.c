/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - /bin/dessin : dessine dans /dev/fb0, comme le ferait un serveur X
 * (Xfbdev). Un programme Linux ordinaire (gcc + glibc), sans rien de propre a LexCore.
 * Il verifie le mode de l'ecran, prend l'ecran (KDSETMODE KD_GRAPHICS), peint un
 * degrade sur tout l'ecran et un carre orange de 200 x 200 au centre (mmap), le
 * relit par read(), puis attend 300 ms : la console ne doit rien effacer pendant
 * ce temps. "dessin N" attend N secondes de plus (le temps d'une photo de l'ecran).
 * L'enclos : /dev/fb0 est invisible dans un enclos qui ne le permet pas
 * expressement, meme si /dev y est permis. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include <linux/fb.h>
#include <linux/kd.h>

#define ORANGE 0xFF8C00u
static int echecs;
static struct fb_var_screeninfo v;

static void voir(int ok, const char *quoi) {
    printf("  [%s] %s\n", ok ? "ok" : "ECHEC", quoi);
    if (!ok) echecs++;
}

static uint32_t couleur(uint32_t rgb) {     /* 0xRRGGBB -> le format de l'ecran */
    return (rgb >> 16 & 0xFF) << v.red.offset | (rgb >> 8 & 0xFF) << v.green.offset | (rgb & 0xFF) << v.blue.offset;
}

/* Le degrade : rouge de gauche a droite, vert de haut en bas, bleu a l'envers du rouge */
static uint32_t degrade(uint32_t x, uint32_t y) {
    uint32_t r = x * 255 / (v.xres - 1), g = y * 255 / (v.yres - 1);
    return r << 16 | g << 8 | (255 - r);
}

/* Un enfant entre dans un enclos, essaie d'ouvrir /dev/fb0 : rend 0 s'il l'a vu */
static int voit_ecran(const char *liste) {
    pid_t p = fork();
    if (p == 0) {
        if (syscall(1000, liste, strlen(liste)) != 0) _exit(2);
        int fd = open("/dev/fb0", O_RDWR);
        int nul = open("/dev/null", O_RDONLY);
        _exit(nul < 0 ? 3 : fd >= 0 ? 0 : errno == ENOENT ? 1 : 4);
    }
    int s = 0;
    waitpid(p, &s, 0);
    return WIFEXITED(s) ? WEXITSTATUS(s) : 5;
}

int main(int argc, char **argv) {
    int attente = argc > 1 ? atoi(argv[1]) : 0;
    voir(voit_ecran("r /dev\nr /lib\n") == 1, "enclos avec /dev : /dev/fb0 reste invisible (ENOENT)");
    voir(voit_ecran("r /dev\nw /dev/fb0\n") == 0, "enclos qui permet /dev/fb0 : l'ecran s'ouvre");

    int fd = open("/dev/fb0", O_RDWR);
    voir(fd >= 0, "open /dev/fb0");
    if (fd < 0) return 1;
    struct fb_fix_screeninfo f;
    memset(&v, 0, sizeof v);
    memset(&f, 0, sizeof f);
    voir(ioctl(fd, FBIOGET_VSCREENINFO, &v) == 0 && v.xres >= 640 && v.yres >= 400 && v.bits_per_pixel == 32
         && v.red.length == 8 && v.green.length == 8 && v.blue.length == 8,
         "FBIOGET_VSCREENINFO : 32 bits, 8 bits par couleur");
    voir(ioctl(fd, FBIOGET_FSCREENINFO, &f) == 0 && f.line_length >= v.xres * 4 && f.smem_len >= f.line_length * v.yres
         && f.visual == FB_VISUAL_TRUECOLOR && f.type == FB_TYPE_PACKED_PIXELS,
         "FBIOGET_FSCREENINFO : couleurs vraies, octets par ligne");
    printf("  ecran : %u x %u, %u octets par ligne\n", v.xres, v.yres, f.line_length);
    struct fb_var_screeninfo autre = v;
    autre.xres = v.xres + 16;
    voir(ioctl(fd, FBIOPUT_VSCREENINFO, &autre) < 0, "FBIOPUT_VSCREENINFO : un autre mode est refuse");

    int mode = -1;
    voir(ioctl(0, KDSETMODE, KD_GRAPHICS) == 0 && ioctl(0, KDGETMODE, &mode) == 0 && mode == KD_GRAPHICS,
         "KDSETMODE KD_GRAPHICS : le programme prend l'ecran");

    uint8_t *ecran = mmap(0, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    voir(ecran != MAP_FAILED, "mmap de l'ecran (MAP_SHARED)");
    if (ecran == MAP_FAILED) return 1;
    uint32_t cx = v.xres / 2, cy = v.yres / 2;
    for (uint32_t y = 0; y < v.yres; y++) {
        uint32_t *ligne = (uint32_t *)(ecran + y * f.line_length);
        for (uint32_t x = 0; x < v.xres; x++)
            ligne[x] = couleur(x + 100 >= cx && x < cx + 100 && y + 100 >= cy && y < cy + 100 ? ORANGE : degrade(x, y));
    }

    uint32_t lu = 0, pos = cy * f.line_length + cx * 4;
    voir(lseek(fd, pos, SEEK_SET) == (off_t)pos && read(fd, &lu, 4) == 4 && lu == couleur(ORANGE),
         "read() relit le pixel dessine par mmap");
    uint32_t bleu = couleur(0x0000FF), garde = 0;
    pos = 10 * f.line_length + 10 * 4;
    memcpy(&garde, ecran + pos, 4);
    voir(lseek(fd, pos, SEEK_SET) == (off_t)pos && write(fd, &bleu, 4) == 4 && memcmp(ecran + pos, &bleu, 4) == 0,
         "write() pose un pixel, mmap le voit");
    memcpy(ecran + pos, &garde, 4);
    voir(mmap(0, 4096, PROT_READ, MAP_PRIVATE, fd, 0) == MAP_FAILED, "mmap MAP_PRIVATE de l'ecran est refuse");

    usleep(300000);                            /* la console dessinerait ici si elle n'etait pas en pause */
    uint32_t centre;
    memcpy(&centre, ecran + cy * f.line_length + cx * 4, 4);
    voir(centre == couleur(ORANGE), "300 ms plus tard, la console n'a pas efface le carre");
    printf("dessin : %s\n", echecs ? "des essais ont echoue" : "tout est juste");
    fflush(stdout);
    if (attente > 0) sleep((unsigned)attente);
    munmap(ecran, f.smem_len);
    close(fd);
    return echecs ? 1 : 0;
}
