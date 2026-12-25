// What the shared Blood code needs from Linux: sockets, shared memory, locks and starting copies
// of itself. Names and results match what the Windows side of `Win` gives.
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <limits.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

typedef uint64_t u64;
#define NONE UINT64_MAX

u64 bm_ticks(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
void bm_sleep(uint32_t ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000 }; while (nanosleep(&t, &t) && errno == EINTR) {} }

// ---- memory ----
u64 bm_memory(u64 at, u64 size, uint32_t kind, uint32_t prot) {
    (void)kind; (void)prot;
    void *p = mmap((void *)at, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | (at ? MAP_FIXED_NOREPLACE : 0), -1, 0);
    if (p == MAP_FAILED) return 0;
    if (at && (u64)p != at) { munmap(p, size); return 0; }
    return (u64)p;
}

// A private folder that is emptied when you log out.
static const char *run_dir(void) {
    static char dir[PATH_MAX];
    if (dir[0]) return dir;
    const char *x = getenv("XDG_RUNTIME_DIR");
    if (x && *x) snprintf(dir, sizeof dir, "%s/bloodymirror", x);
    else snprintf(dir, sizeof dir, "/tmp/bloodymirror-%u", (unsigned)getuid());
    mkdir(dir, 0700);
    struct stat s;
    if (lstat(dir, &s) || !S_ISDIR(s.st_mode) || s.st_uid != getuid() || (s.st_mode & 077)) { fprintf(stderr, "bloodymirror: %s isn't a private folder\n", dir); exit(3); }
    return dir;
}
static int run_file(const char *name) {
    char path[PATH_MAX], clean[128]; size_t n = 0;
    for (; name[n] && n < sizeof clean - 1; n++) clean[n] = strchr("/\\ ", name[n]) ? '-' : name[n];
    clean[n] = 0;
    if (snprintf(path, sizeof path, "%s/%s", run_dir(), clean) >= (int)sizeof path) return -1;
    return open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
}
// The block that the window and the sharing copy both see, always at the same address.
int bm_share_block(const char *name, u64 at, u64 size) {
    int fd = run_file(name);
    if (fd < 0 || ftruncate(fd, (off_t)size)) return 0;
    void *p = mmap((void *)at, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED_NOREPLACE, fd, 0);
    close(fd);
    return p != MAP_FAILED && (u64)p == at;
}

// ---- one copy at a time ----
static uint32_t last_error;
// Waits a little, because the copy being replaced may still be on its way out.
u64 bm_claim(u64 security, int own, const char *name) {
    (void)security; (void)own;
    int fd = run_file(name);
    last_error = 183;
    if (fd < 0) return 0;
    for (int i = 0; i < 80; i++) { if (!flock(fd, LOCK_EX | LOCK_NB)) { last_error = 0; return (u64)fd + 1; } bm_sleep(100); }
    close(fd);
    return 0;
}
uint32_t bm_last_error(void) { return last_error; }
int bm_running(const char *name) {
    int fd = run_file(name);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_SH | LOCK_NB) != 0;
    close(fd);
    return busy;
}

// Starts another copy that outlives this one. An AppImage has to be started from its own file: the
// folder this copy runs from goes away with it.
int bm_start(const char *arg) {
    const char *image = getenv("APPIMAGE");
    char self[PATH_MAX];
    if (!image || !*image) { ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1); if (n < 1) return 0; self[n] = 0; image = self; }
    pid_t p = fork();
    if (p < 0) return 0;
    if (!p) {
        setsid();
        if (fork()) _exit(0);
        int null = open("/dev/null", O_RDWR);
        const char *log = getenv("BLOODYMIRROR_LOG");
        int to = log && *log ? open(log, O_WRONLY | O_CREAT | O_APPEND, 0600) : null;
        if (null >= 0) dup2(null, 0);
        if (to >= 0) { dup2(to, 1); dup2(to, 2); }
        execl(image, image, arg, (char *)NULL);
        _exit(127);
    }
    waitpid(p, NULL, 0);
    return 1;
}

// ---- small things ----
static int put(char *out, u64 cap, const char *s) { size_t n = s ? strlen(s) : 0; if (n + 1 > cap) return 0; memcpy(out, s ? s : "", n + 1); return (int)n; }
int bm_env(const char *name, char *out, uint32_t cap) { return put(out, cap, getenv(name)); }
int bm_host_name(char *out, uint32_t cap) { char h[256] = ""; gethostname(h, sizeof h - 1); return put(out, cap, h); }
// The settings folder, made if needed, with a slash at the end.
int bm_config_dir(char *out, uint32_t cap) {
    char dir[PATH_MAX]; const char *x = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    if (x && *x == '/') snprintf(dir, sizeof dir, "%s", x); else snprintf(dir, sizeof dir, "%s/.config", home ? home : "");
    mkdir(dir, 0700);
    size_t n = strlen(dir);
    if (n + 16 > sizeof dir) return 0;
    strcpy(dir + n, "/bloodymirror/");
    mkdir(dir, 0700);
    chmod(dir, 0700);
    umask(077);
    return put(out, cap, dir);
}
// Linux has no per-account lock that is there on every desktop, so the key is kept as it is, in a
// file only you can read.
int bm_protect(const uint8_t *in, size_t n, uint8_t *out, int cap, int open) { (void)open; if (n > (size_t)cap) return 0; memcpy(out, in, n); return (int)n; }
int bm_ask_password(char *out, uint32_t cap) {
    struct termios was, now; int tty = !tcgetattr(0, &was);
    if (tty) { fputs("Password: ", stderr); now = was; now.c_lflag &= ~(tcflag_t)ECHO; tcsetattr(0, TCSAFLUSH, &now); }
    int ok = fgets(out, (int)cap, stdin) != NULL;
    if (tty) { tcsetattr(0, TCSAFLUSH, &was); fputc('\n', stderr); }
    if (!ok) { out[0] = 0; return 0; }
    out[strcspn(out, "\r\n")] = 0;
    return (int)strlen(out);
}
void bm_say(const char *s) { fprintf(stderr, "%s\n", s); }

// ---- sockets ----
int bm_sock_error(void) { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 10035 : errno; }
int bm_recv(u64 s, uint8_t *p, size_t n, int f) { return (int)recv((int)s, p, n, f); }
int bm_send(u64 s, const uint8_t *p, size_t n, int f) { return (int)send((int)s, p, n, f | MSG_NOSIGNAL); }
int bm_close(u64 s) { return close((int)s); }

// The list has Windows' layout: socket (8), wanted (2), got (2), padding (4).
int bm_poll(u64 list, uint32_t n, int ms) {
    struct { u64 s; int16_t want, got; int32_t pad; } *w = (void *)list;
    struct pollfd p[64];
    if (n > 64) n = 64;
    for (uint32_t i = 0; i < n; i++) p[i] = (struct pollfd){ (int)w[i].s, (short)((w[i].want & 0x0100 ? POLLIN : 0) | (w[i].want & 0x0010 ? POLLOUT : 0)), 0 };
    int r = poll(p, n, ms);
    for (uint32_t i = 0; i < n; i++) w[i].got = r > 0 ? p[i].revents : 0;
    return r;
}

u64 bm_dial(const char *host, uint32_t port, int ms) {
    char service[8]; snprintf(service, sizeof service, "%u", port & 0xffff);
    struct addrinfo want = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *list = NULL;
    if (getaddrinfo(host, service, &want, &list) || !list) return NONE;
    int s = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0), one = 1, bad = 0; socklen_t len = sizeof bad;
    if (s >= 0) {
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        int now = connect(s, list->ai_addr, list->ai_addrlen);
        struct pollfd p = { s, POLLOUT, 0 };
        if ((now && errno != EINPROGRESS) || poll(&p, 1, ms) != 1 || getsockopt(s, SOL_SOCKET, SO_ERROR, &bad, &len) || bad) { close(s); s = -1; }
    }
    freeaddrinfo(list);
    return s < 0 ? NONE : (u64)s;
}

// Asks the local network who has this name; see net.c. Linux firewalls drop answers to a broadcast,
// so small networks are also asked one address at a time.
uint32_t bm_find(const char *tag, size_t len, uint32_t port, int ms) {
    char ask[20] = "BMQ1", got[64]; uint32_t found = 0; int yes = 1;
    if (len != 16) return 0;
    memcpy(ask + 4, tag, 16);
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (s < 0) return 0;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) }, from;
    to.sin_addr.s_addr = INADDR_BROADCAST;
    sendto(s, ask, 20, 0, (struct sockaddr *)&to, sizeof to);
    struct ifaddrs *all = NULL;
    if (!getifaddrs(&all)) for (struct ifaddrs *i = all; i; i = i->ifa_next) {
        if (!i->ifa_addr || !i->ifa_netmask || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & (IFF_LOOPBACK | IFF_POINTOPOINT))) continue;
        uint32_t me = ntohl(((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr), mask = ntohl(((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr);
        if (mask < 0xffffff00u) mask = 0xffffff00u;
        for (uint32_t a = (me & mask) + 1; a < (me | ~mask); a++) if (a != me) { to.sin_addr.s_addr = htonl(a); sendto(s, ask, 20, 0, (struct sockaddr *)&to, sizeof to); }
    }
    if (all) freeifaddrs(all);
    for (u64 end = bm_ticks() + (u64)ms, now; !found && (now = bm_ticks()) < end;) {
        struct pollfd p = { s, POLLIN, 0 };
        if (poll(&p, 1, (int)(end - now)) < 1) continue;
        socklen_t flen = sizeof from; ssize_t n = recvfrom(s, got, sizeof got, 0, (struct sockaddr *)&from, &flen);
        if (n == 20 && !memcmp(got, "BMA1", 4) && !memcmp(got + 4, tag, 16)) found = from.sin_addr.s_addr;
    }
    close(s);
    return found;
}
