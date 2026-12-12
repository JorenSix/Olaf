// Cosmopolitan supplies process startup and the embedded /zip filesystem.
#include <cosmo.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern void olaf_sha256(const unsigned char *, size_t, unsigned char *);

struct Payload {
    const char *name;
    const char *sha;
    size_t size;
};

static const struct Payload payloads[] = {
#include "payloads.h"
};

static const struct Payload *select_payload(void) {
#ifdef __aarch64__
    const char *arch = "aarch64";
#else
    const char *arch = "x86_64";
#endif
    const char *os = IsXnu() ? "macos" :
                     IsLinux() ? "linux" :
                     IsWindows() ? "windows" :
                     IsFreebsd() ? "freebsd" :
                     IsOpenbsd() ? "openbsd" :
                     IsNetbsd() ? "netbsd" : NULL;
    if (!os) return NULL;
    char name[64];
    snprintf(name, sizeof(name), "%s-%s", os, arch);
    for (size_t i = 0; i < sizeof(payloads) / sizeof(*payloads); ++i)
        if (!strcmp(name, payloads[i].name)) return &payloads[i];
    return NULL;
}

// Bound allocations and reads by the sizes compiled into the launcher.
static int verified(const char *path, const struct Payload *p, unsigned char *data) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return 0;
    struct stat st;
    size_t pos = 0;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size == p->size) {
        while (pos < p->size) {
            ssize_t n = read(fd, data + pos, p->size - pos);
            if (n <= 0) break;
            pos += n;
        }
    }
    close(fd);
    if (pos != p->size) return 0;

    unsigned char hash[32];
    char hex[65];
    olaf_sha256(data, pos, hash);
    for (int i = 0; i < 32; ++i) snprintf(hex + 2*i, 3, "%02x", hash[i]);
    return !strcmp(hex, p->sha);
}

static int install(const char *dir, const char *dest, const struct Payload *p,
                   unsigned char *data) {
    if (verified(dest, p, data) && access(dest, X_OK) == 0) return 0;
    char source[128], tmp[PATH_MAX];
    snprintf(source, sizeof(source), "/zip/payload/%s", p->name);
    if (!verified(source, p, data)) {
        fprintf(stderr, "olaf: embedded %s failed integrity check\n", p->name);
        return -1;
    }
    // dest's longer suffix was already checked against PATH_MAX.
    if (snprintf(tmp, sizeof(tmp), "%s/.tmp.XXXXXX", dir) >= PATH_MAX) return -1;
    int fd = mkstemp(tmp);
    if (fd < 0) { perror("olaf: create temporary executable"); return -1; }
    size_t pos = 0;
    while (pos < p->size) {
        ssize_t n = write(fd, data + pos, p->size - pos);
        if (n <= 0) break;
        pos += n;
    }
    int failed = close(fd);
    if (pos == p->size && !failed && !chmod(tmp, 0700) && !rename(tmp, dest)) return 0;
    int err = errno;
    unlink(tmp);
    // A concurrent first invocation may have won the rename on Windows.
    if (verified(dest, p, data)) return 0;
    errno = err;
    perror("olaf: install cached executable");
    return -1;
}

int main(int argc, char **argv) {
    const struct Payload *p = select_payload();
    if (!p) { fprintf(stderr, "olaf: unsupported operating system or CPU\n"); return 126; }
    const char *home = getenv("HOME");
    if (!home) home = getenv("USERPROFILE");
    if (!home) {
        fprintf(stderr, "olaf: neither HOME nor USERPROFILE is set\n");
        return 1;
    }
    char dir[PATH_MAX], dest[PATH_MAX];
    if (!*home || (!IsWindows() && *home != '/') ||
        snprintf(dir, sizeof(dir), "%s/.olaf-ape", home) >= PATH_MAX ||
        snprintf(dest, sizeof(dest), "%s/%s%s", dir, p->sha, IsWindows() ? ".exe" : "") >= PATH_MAX) {
        fprintf(stderr, "olaf: invalid home directory for APE cache\n");
        return 126;
    }
    struct stat st;
    if ((mkdir(dir, 0700) && errno != EEXIST) || lstat(dir, &st) || !S_ISDIR(st.st_mode) ||
        (!IsWindows() && (st.st_uid != geteuid() || (st.st_mode & 0077)))) {
        fprintf(stderr, "olaf: need private writable cache at %s\n", dir);
        return 126;
    }
    unsigned char *data = malloc(p->size);
    if (!data || install(dir, dest, p, data)) return 126;
    free(data);
    char *path = GetProgramExecutableName();
    // Translate Cosmopolitan's /C/... convention for the native Windows CLI.
    if (IsWindows() && path[0] == '/' && path[1] && path[2] == '/') {
        path = strdup(path);
        path[0] = path[1];
        path[1] = ':';
    }
    if (setenv("OLAF_APE_PATH", path, 1)) { perror("olaf: set launcher path"); return 126; }
    execv(dest, argv);
    perror(dest);
    return 126;
}
