/* SPDX-License-Identifier: GPL-3.0-or-later */
/* LexCore - journal des appels systeme : notre « strace » maison.
 *   trace non      : silence
 *   trace manques  : (par defaut) appels inconnus et options pas encore la
 *   trace tout     : chaque appel d'un programme, avec son resultat
 * Sert a voir ce qu'un gros programme (Wine...) demande et que LexCore n'a pas. */
#include "journal.h"
#include "console.h"
#include "tache.h"

int journal_niveau = JOURNAL_MANQUES;

static const struct { uint32_t numero; const char *nom; } noms[] = {
    { 1, "exit" },
    { 2, "fork" },
    { 3, "read" },
    { 4, "write" },
    { 5, "open" },
    { 6, "close" },
    { 7, "waitpid" },
    { 10, "unlink" },
    { 11, "execve" },
    { 12, "chdir" },
    { 13, "time" },
    { 19, "lseek" },
    { 20, "getpid" },
    { 24, "getuid" },
    { 29, "pause" },
    { 33, "access" },
    { 37, "kill" },
    { 38, "rename" },
    { 39, "mkdir" },
    { 40, "rmdir" },
    { 41, "dup" },
    { 42, "pipe" },
    { 45, "brk" },
    { 47, "getgid" },
    { 49, "geteuid" },
    { 50, "getegid" },
    { 54, "ioctl" },
    { 55, "fcntl" },
    { 57, "setpgid" },
    { 60, "umask" },
    { 63, "dup2" },
    { 64, "getppid" },
    { 65, "getpgrp" },
    { 66, "setsid" },
    { 78, "gettimeofday" },
    { 85, "readlink" },
    { 91, "munmap" },
    { 92, "truncate" },
    { 93, "ftruncate" },
    { 114, "wait4" },
    { 118, "fsync" },
    { 119, "sigreturn" },
    { 120, "clone" },
    { 122, "uname" },
    { 125, "mprotect" },
    { 132, "getpgid" },
    { 133, "fchdir" },
    { 140, "llseek" },
    { 142, "newselect" },
    { 145, "readv" },
    { 146, "writev" },
    { 147, "getsid" },
    { 148, "fdatasync" },
    { 158, "sched_yield" },
    { 162, "nanosleep" },
    { 168, "poll" },
    { 172, "prctl" },
    { 173, "rt_sigreturn" },
    { 174, "rt_sigaction" },
    { 175, "rt_sigprocmask" },
    { 176, "rt_sigpending" },
    { 179, "rt_sigsuspend" },
    { 183, "getcwd" },
    { 186, "sigaltstack" },
    { 187, "sendfile" },
    { 190, "vfork" },
    { 191, "ugetrlimit" },
    { 192, "mmap2" },
    { 193, "truncate64" },
    { 194, "ftruncate64" },
    { 195, "stat64" },
    { 196, "lstat64" },
    { 197, "fstat64" },
    { 199, "getuid32" },
    { 200, "getgid32" },
    { 201, "geteuid32" },
    { 202, "getegid32" },
    { 219, "madvise" },
    { 220, "getdents64" },
    { 221, "fcntl64" },
    { 224, "gettid" },
    { 238, "tkill" },
    { 239, "sendfile64" },
    { 240, "futex" },
    { 242, "sched_getaffinity" },
    { 243, "set_thread_area" },
    { 252, "exit_group" },
    { 258, "set_tid_address" },
    { 265, "clock_gettime" },
    { 267, "clock_nanosleep" },
    { 270, "tgkill" },
    { 295, "openat" },
    { 296, "mkdirat" },
    { 300, "fstatat64" },
    { 301, "unlinkat" },
    { 302, "renameat" },
    { 305, "readlinkat" },
    { 307, "faccessat" },
    { 309, "ppoll" },
    { 311, "set_robust_list" },
    { 330, "dup3" },
    { 331, "pipe2" },
    { 340, "prlimit64" },
    { 353, "renameat2" },
    { 355, "getrandom" },
    { 383, "statx" },
    { 384, "arch_prctl" },
    { 386, "rseq" },
    { 403, "clock_gettime64" },
    { 407, "clock_nanosleep64" },
    { 414, "ppoll64" },
    { 422, "futex_time64" },
    { 435, "clone3" },
    { 439, "faccessat2" }
};

const char *journal_nom_appel(uint32_t numero) {
    for (uint32_t i = 0; i < sizeof noms / sizeof noms[0]; i++)
        if (noms[i].numero == numero) return noms[i].nom;
    return 0;
}

static void entete(void) {
    console_couleur(JAUNE, NOIR);
    kprintf("[trace] %s %u", tache_nom(), tache_tgid());
    if (tache_id() != tache_tgid()) kprintf("/%u", tache_id());
    kprintf(" : ");
}

void journal_inconnu(uint32_t numero) {
    if (journal_niveau < JOURNAL_MANQUES) return;
    entete();
    kprintf("appel systeme Linux %u inconnu de LexCore\n", numero);
    console_couleur(GRIS_CLAIR, NOIR);
}

void journal_manque(const char *quoi) {
    if (journal_niveau < JOURNAL_MANQUES) return;
    entete();
    kprintf("pas encore la : %s\n", quoi);
    console_couleur(GRIS_CLAIR, NOIR);
}

void journal_manque_nombre(const char *quoi, uint32_t n) {
    if (journal_niveau < JOURNAL_MANQUES) return;
    entete();
    kprintf("pas encore la : %s %u (0x%x)\n", quoi, n, n);
    console_couleur(GRIS_CLAIR, NOIR);
}

void journal_appel(uint32_t numero, uint32_t a, uint32_t b, uint32_t c, int32_t resultat) {
    if (journal_niveau < JOURNAL_TOUT) return;
    const char *nom = journal_nom_appel(numero);
    entete();
    if (nom) kprintf("%s", nom); else kprintf("appel %u", numero);
    kprintf("(%x, %x, %x) = ", a, b, c);
    if (resultat < 0 && resultat > -4096) kprintf("-%u\n", (uint32_t)-resultat);
    else kprintf("%x\n", (uint32_t)resultat);
    console_couleur(GRIS_CLAIR, NOIR);
}
