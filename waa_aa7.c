/*
 * waa_aa.c - Stufe aa1: Bruecke WLAN/TCP -> AndroidAuto-Prozess (Delphi MST2 P0231D).
 *
 * Per LD_PRELOAD in /extbin/apps/bin/AndroidAuto (Launcher mit Einmal-Permit).
 *  1. Aufzeichnen (passiv): SAL_Subscribe/SAL_Receive mitlesen, Server-Thread merken (abonniert 0x4df),
 *     bei kabelgebundener Sitzung die Nutzdaten von EV_MH_USB_DEVICE_INFO (0x4df, Status 4, Medientyp 11)
 *     und EV_AA_START_SERVICE (0x170f) als Datei sichern. aoa_*-Aufrufe protokollieren (erste N).
 *  2. Bruecke (aktiv): TCP-Lauscher 5288 im WLAN-Stack (SOCK=/dev/d_ugzzf nur fuer socket()).
 *     Verbindet sich das Handy: gesicherte 0x4df (Pfad -> /dev/waa0) + 0x170f per SAL_Send an den
 *     Server-Thread. AndroidAuto ruft dann aoa_init(path=/dev/waa0) -> wir rufen den Callback mit
 *     einem Schein-Handle; aoa_bulk_rx/tx fuer dieses Handle laufen ueber den TCP-Socket.
 *     Alle echten USB-Pfade gehen unveraendert an libaoa.
 * Binaeranalyse: aoa_init(0,&info{path,devno,busno,..},cb,arg,0x11); cb(hdl,arg);
 *   aoa_bulk_rx(hdl,ep,5000,void**buf,size_t*len,0) -> 0 ok, 10 Timeout; aoa_bulk_tx(hdl,ep,5000,buf,&len,0).
 *   SAL_Message: +4 Groesse, +8 Daten, +0xc Ereignis (u16). Server::onMessage 0x4df: Daten+8 Status==4,
 *   +0xc !=0, +0x14 Medientyp==11, +0x195 busno, +0x196 devno, +0x1a0 Pfad.
 */
#include <stddef.h>
int open(const char *path, int flags, ...);
long write(int fd, const void *buf, unsigned long n);
long read(int fd, void *buf, unsigned long n);
int close(int fd);
void *dlsym(void *handle, const char *name);
void *dlopen(const char *path, int mode);
int unsetenv(const char *name);
int setenv(const char *n, const char *v, int o);
int pthread_create(void *tid, const void *attr, void *(*fn)(void *), void *arg);
int unlink(const char *path);
int rename(const char *a, const char *b);
int usleep(unsigned us);
int access(const char *p, int m);
int rename(const char *a, const char *b);
struct tspec { long sec, nsec; };
int clock_gettime(int id, struct tspec *t);
static unsigned now_ms(void) { struct tspec t; clock_gettime(0, &t); return (unsigned)(t.sec * 1000 + t.nsec / 1000000); }

#define RTLD_NOW 2
#define O_RDONLY 0x0
#define O_WRONLY 0x1
#define O_TRUNC 0x200
#define O_APPEND 0x8
#define O_CREAT 0x100
#ifndef DIR_W
#define DIR_W "/extbin/apps/waa/"
#endif
#define LOGF DIR_W "aa.log"
#define EV4DF DIR_W "ev_4df.bin"
#define EV170F DIR_W "ev_170f.bin"
#define AUS DIR_W "aus"
#define SEQF DIR_W "hmi_seq.bin"
#define SEQN DIR_W "hmi_seq.new"
#define EV170N DIR_W "ev_170f.new"
#define NOREPLAY DIR_W "kein_replay"
#define PORT 5288
#define WAAPATH "/dev/waa0"

#ifdef HOST_LINUX
#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define SOCKLIB "libc.so.6"
#define XSALLIB "libxsal_mock.so"
#define AOALIB "libaoa_mock.so"
#define O_TRUNC_ 0x200
struct sin { unsigned short fam; unsigned short port; unsigned int addr; unsigned char zero[8]; };
#else
#define SOL_SOCKET 0xffff
#define SO_REUSEADDR 0x0004
#define SO_RCVTIMEO 0x1006
#define SO_SNDTIMEO 0x1005
#define SOCKLIB "libsocket.so.3"
#define XSALLIB "libXSAL.so"
#define AOALIB "libaoa.so.1"
struct sin { unsigned char len, fam; unsigned short port; unsigned int addr; unsigned char zero[8]; };
#endif
#ifdef HOST_LINUX
#define MSG_EV 0x10
#else
#define MSG_EV 0xc
#endif
#define AF_INET 2
#define SOCK_STREAM 1
#define IPPROTO_TCP 6
#define TCP_NODELAY 1
struct tv { long sec, usec; };

/* ---------- Protokoll ---------- */
static const char hx[] = "0123456789abcdef";
static volatile int lk;
static unsigned logged;
static int g_dauer;   /* Dauerbetrieb: wenig schreiben (Flash schonen) */
static void lock(void) { while (__sync_lock_test_and_set(&lk, 1)) usleep(100); }
static void unlock(void) { __sync_lock_release(&lk); }
static void logs(const char *s) {
    if (logged > (g_dauer ? 100000u : 400000u)) return;
    int fd = open(LOGF, O_WRONLY | O_APPEND | O_CREAT, 0644);
    if (fd < 0) return;
    unsigned n = 0; while (s[n]) n++;
    write(fd, s, n); close(fd); logged += n;
}
static char *ap(char *o, const char *s) { while (*s) *o++ = *s++; return o; }
static char *ahex(char *o, unsigned v) { o = ap(o, "0x"); for (int i = 28; i >= 0; i -= 4) *o++ = hx[(v >> i) & 15]; return o; }
static char *adec(char *o, unsigned v) { char t[12]; int i = 0; do { t[i++] = (char)('0' + v % 10); v /= 10; } while (v); while (i) *o++ = t[--i]; return o; }
static void logv(const char *a, unsigned v, const char *b, unsigned w) {
    char l[256]; char *o = ap(l, a); o = ahex(o, v);
    if (b) { o = ap(o, b); o = ahex(o, w); }
    *o++ = '\n'; *o = 0; lock(); logs(l); unlock();
}
static void logm(const char *s) { lock(); logs(s); logs("\n"); unlock(); }
static void logbytes(const char *a, const unsigned char *p, unsigned n) {
    char l[300]; char *o = ap(l, a);
    for (unsigned i = 0; i < n && i < 96; i++) { *o++ = hx[p[i] >> 4]; *o++ = hx[p[i] & 15]; }
    *o++ = '\n'; *o = 0; lock(); logs(l); unlock();
}
static unsigned slen(const char *s) { unsigned n = 0; while (s && s[n]) n++; return n; }
static int seq(const char *a, const char *b) { if (!a || !b) return 0; while (*a && *a == *b) { a++; b++; } return *a == *b; }

/* ---------- echte Funktionen ---------- */
typedef const void *(*f_recv_msg)(void);
typedef int (*f_subscribe)(const int *, size_t);
typedef int (*f_send)(int, int, int, const void *, size_t);
typedef int (*f_getid)(void);
typedef int (*f_aoa_init)(const char *, void *, void (*)(void *, void *), void *, unsigned);
typedef int (*f_aoa_rx)(void *, unsigned, unsigned, void **, size_t *, unsigned);
typedef int (*f_aoa_tx)(void *, unsigned, unsigned, void *, size_t *, unsigned);
typedef int (*f_aoa_sd)(void);
typedef int (*f_publish)(int, const void *, size_t);
static f_publish r_publish;
static f_recv_msg r_receive; static f_subscribe r_subscribe; static f_send r_send;
static f_getid r_tid, r_app;
static f_aoa_init r_ainit; static f_aoa_rx r_arx; static f_aoa_tx r_atx; static f_aoa_sd r_asd;

typedef int (*f_socket)(int, int, int);
typedef int (*f_setsockopt)(int, int, int, const void *, unsigned);
typedef int (*f_bind)(int, const void *, unsigned);
typedef int (*f_listen)(int, int);
typedef int (*f_accept)(int, void *, unsigned *);
typedef long (*f_recvb)(int, void *, unsigned long, int);
typedef long (*f_sendb)(int, const void *, unsigned long, int);
static f_socket s_socket; static f_setsockopt s_setsockopt; static f_bind s_bind; static f_listen s_listen;
static f_accept s_accept; static f_recvb s_recv; static f_sendb s_send;

static int off;            /* Notaus */
static void resolve(void) {
    static int done; if (done) return; done = 1;
    void *x = dlopen(XSALLIB, RTLD_NOW), *a = dlopen(AOALIB, RTLD_NOW), *s = dlopen(SOCKLIB, RTLD_NOW);
    if (x) {
        r_receive = (f_recv_msg)dlsym(x, "SAL_Receive"); r_subscribe = (f_subscribe)dlsym(x, "SAL_Subscribe");
        r_send = (f_send)dlsym(x, "SAL_Send"); r_publish = (f_publish)dlsym(x, "SAL_Publish"); r_tid = (f_getid)dlsym(x, "SAL_Get_Thread_Id"); r_app = (f_getid)dlsym(x, "SAL_Get_App_Id");
    }
    if (a) {
        r_ainit = (f_aoa_init)dlsym(a, "aoa_init"); r_arx = (f_aoa_rx)dlsym(a, "aoa_bulk_rx");
        r_atx = (f_aoa_tx)dlsym(a, "aoa_bulk_tx"); r_asd = (f_aoa_sd)dlsym(a, "aoa_shutdown");
    }
    if (s) {
        s_socket = (f_socket)dlsym(s, "socket"); s_setsockopt = (f_setsockopt)dlsym(s, "setsockopt");
        s_bind = (f_bind)dlsym(s, "bind"); s_listen = (f_listen)dlsym(s, "listen"); s_accept = (f_accept)dlsym(s, "accept");
        s_recv = (f_recvb)dlsym(s, "recv"); s_send = (f_sendb)dlsym(s, "send");
    }
    logv("aufgeloest: xsal=", (unsigned)(size_t)x, " aoa=", (unsigned)(size_t)a);
    if (!r_receive || !r_subscribe || !r_send || !r_tid || !r_app) logm("FEHLER: XSAL-Funktionen fehlen");
    if (!r_ainit || !r_arx || !r_atx || !r_asd) logm("FEHLER: aoa-Funktionen fehlen");
    if (!s_socket || !s_accept || !s_recv || !s_send) logm("FEHLER: Socket-Funktionen fehlen");
}

/* ---------- Zustand ---------- */
static volatile int g_srv_tid = -1, g_app = -1;
static volatile int g_sock = -1;          /* aktive WLAN-Verbindung */
static volatile int g_ls = -1;            /* Lausch-Socket */
static void (*volatile g_cb)(void *, void *);
static void *volatile g_arg;
/* Je TCP-Verbindung ein eigenes Schein-Handle: alte Lese-/Schreib-Threads einer beendeten
 * Sitzung duerfen NIE vom neuen Socket lesen (sonst SSL "bad record mac"). */
struct waah { unsigned magic; volatile int sock; volatile int dead; };
static struct waah g_h[8];
static volatile unsigned g_hn;
static struct waah *volatile g_cur;      /* Handle der juengsten Verbindung */
static int is_waa(void *h) { return h >= (void *)&g_h[0] && h < (void *)&g_h[8]; }
static unsigned char rxbuf[16384];
static unsigned n_rx, n_tx, n_ev;
static volatile int g_waa_active;   /* letzte aoa_init war WLAN */
static volatile int g_injecting;     /* wir senden gerade selbst */
static volatile int g_replay_go;
static volatile int g_nat170f, g_natmode, g_replaying, g_published, g_rpend;
static unsigned char g_e4pub[4096]; static int g_n4pub;
static void unpublish(const char *why);
static volatile int g_vaoa_fw; static volatile int g_usb_active;    /* echte USB-Sitzung laeuft -> WLAN abweisen */
static volatile int g_rec; static unsigned g_rec_t0, g_rec_n;
static int hmi_ev(unsigned ev) { return ev == 0x16f4 || ev == 0x170c || ev == 0x170d || ev == 0x170e || ev == 0x16fd || ev == 0x1712; }
static void rec_stop(const char *why) {
    if (!g_rec) return;
    g_rec = 0;
    if (g_rec_n >= 2) {
        rename(EV170N, EV170F); rename(SEQN, SEQF);
        logv("  HMI-Aufzeichnung uebernommen, Ereignisse=", g_rec_n, 0, 0);
    } else logv("  HMI-Aufzeichnung verworfen (zu wenig Ereignisse) n=", g_rec_n, 0, 0);
    logm(why);
}
static void seq_add(unsigned ev, const unsigned char *d, unsigned sz) {
    int fd = open(SEQN, O_WRONLY | O_APPEND | O_CREAT, 0644); if (fd < 0) return;
    unsigned h[3]; h[0] = ev; h[1] = now_ms() - g_rec_t0; h[2] = sz;
    write(fd, h, sizeof h); write(fd, d, sz); close(fd); g_rec_n++;
}

static int save(const char *p, const void *d, unsigned n) {
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    long w = write(fd, d, n); close(fd); return w == (long)n ? 0 : -1;
}
static int load(const char *p, unsigned char *d, unsigned max) {
    int fd = open(p, O_RDONLY); if (fd < 0) return -1;
    long n = read(fd, d, max); close(fd); return (int)n;
}

/* ---------- XSAL-Hooks ---------- */
int SAL_Subscribe(const int *ev, size_t n) {
    resolve();
    int has = 0; char l[400]; char *o = ap(l, "SAL_Subscribe tid=");
    int t = r_tid ? r_tid() : -1; o = adec(o, (unsigned)t); o = ap(o, " ev:");
    for (size_t i = 0; i < n && i < 40; i++) { *o++ = ' '; o = ahex(o, (unsigned)ev[i]); if (ev[i] == 0x4df) has = 1; }
    *o = 0; logm(l);
    if (has) { g_srv_tid = t; g_app = r_app ? r_app() : -1; logv("Server-Thread erkannt tid=", (unsigned)t, " app=", (unsigned)g_app); }
    return r_subscribe ? r_subscribe(ev, n) : 0;
}

const void *SAL_Receive(void) {
    resolve();
    const unsigned char *m = r_receive ? (const unsigned char *)r_receive() : 0;
    if (!m || off) return m;
    unsigned ev = m[MSG_EV] | (m[MSG_EV + 1] << 8);
    unsigned sz = m[4] | (m[5] << 8) | (m[6] << 16) | ((unsigned)m[7] << 24);
    const unsigned char *d = *(const unsigned char *const *)(m + 8);
    if (!g_dauer && ev != 0x1280 && ev != 0x127f && n_ev < 4000) { n_ev++; logv("RX ev=", ev, " size=", sz); }
    if (!g_dauer && d && sz > 0 && sz <= 4096 && ev != 0x1280 && ev != 0x127f && ev != 0x4df && ev != 0x170f) {
        if (n_ev < 4000) logbytes("  daten: ", d, sz < 64 ? sz : 64);
        if (g_rec && hmi_ev(ev) && now_ms() - g_rec_t0 < 20000 && g_rec_n < 40) { seq_add(ev, d, sz); logv("  -> HMI-Folge aufgezeichnet ev=", ev, " ms=", now_ms() - g_rec_t0); }
        if (g_rec && now_ms() - g_rec_t0 >= 20000) rec_stop("  (20 s um)");
        if (!g_waa_active) {
            char fn[64]; char *o = ap(fn, DIR_W "ev_"); for (int i = 12; i >= 0; i -= 4) *o++ = hx[(ev >> i) & 15];
            o = ap(o, ".bin"); *o = 0; save(fn, d, sz);
        }
    }
    if (ev == 0x170f && !g_injecting && g_published) { g_nat170f = 1; logm("  !!! START_SERVICE kam vom Radio selbst (AppConnect) !!!"); }
    if (ev == 0x170c || ev == 0x170d || ev == 0x1712) {
        if (g_rpend > 0) g_rpend--;              /* eigenes nachgespieltes Ereignis */
        else if ((ev == 0x170c || ev == 0x170d) && g_waa_active) { if (!g_natmode) logm("  !!! SET_MODE kam vom Radio selbst (HMI) !!!"); g_natmode = 1; }
    }
    if ((ev == 0x16f6 || ev == 0x1715) && g_waa_active && !g_replay_go) { g_replay_go = 1; logm("  Video laeuft (WLAN) -> HMI-Nachspielen"); }
    if (ev == 0x1718 && g_rec) rec_stop("  HMI-Aufzeichnung beendet (Sitzungsende)");
    if (ev == 0x4df && d && sz >= 0x1b0) {
        unsigned st = d[8] | (d[9] << 8), mt = d[0x14] | (d[0x15] << 8);
        char l[300]; char *o = ap(l, "  0x4df USB_DEVICE_INFO status="); o = adec(o, st); o = ap(o, " medientyp="); o = adec(o, mt);
        o = ap(o, " devno="); o = adec(o, d[0x196]); o = ap(o, " busno="); o = adec(o, d[0x195]); o = ap(o, " pfad=");
        for (int i = 0; i < 64 && d[0x1a0 + i]; i++) *o++ = (char)d[0x1a0 + i];
        *o = 0; logm(l);
        logbytes("  0x4df kopf: ", d, 48);
        if (st == 1 && g_rec) rec_stop("  HMI-Aufzeichnung beendet (Abziehen)");
        if (st == 1 && !seq((const char *)d + 0x1a0, WAAPATH)) { if (g_usb_active) logm("  USB abgezogen -> WLAN wieder erlaubt"); g_usb_active = 0; }
        int t = r_tid ? r_tid() : -1;
        if (t >= 0 && g_srv_tid != t) { g_srv_tid = t; g_app = r_app ? r_app() : g_app; logv("Server-Thread (aus 0x4df) tid=", (unsigned)t, 0, 0); }
        if (st == 4 && mt == 11 && seq((const char *)d + 0x1a0, WAAPATH)) { g_vaoa_fw = 1; logm("  WLAN-Geraet von MirrorLinkApp auf AOA umgeschaltet (wie Kabel)"); }
        if (st == 4 && mt == 11 && !seq((const char *)d + 0x1a0, WAAPATH) && sz <= 4096) {
            if (save(EV4DF, d, sz) == 0) logm("  -> 0x4df (kabel) gesichert");
        }
    }
    if (ev == 0x170f && d && sz > 0 && sz <= 8192) {
        logbytes("  0x170f START_SERVICE: ", d, sz < 96 ? sz : 96);
        if (!g_injecting && !g_published && !g_waa_active) {
            if (save(EV170N, d, sz) == 0) logm("  -> 0x170f (kabel) vorgemerkt");
            int fd = open(SEQN, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) close(fd);
            g_rec = 1; g_rec_t0 = now_ms(); g_rec_n = 0; logm("  HMI-Aufzeichnung gestartet");
        }
    }
    return m;
}

/* ---------- aoa-Hooks ---------- */
static void *replaythread(void *x) {
    struct waah *h = (struct waah *)x;
    unsigned t0 = now_ms();
    while (!g_replay_go && now_ms() - t0 < 10000 && !h->dead) usleep(20000);
    if (h->dead) return 0;
    if (g_vaoa_fw) { logm("Radio fuehrt die Sitzung selbst (AOA ueber MirrorLinkApp) -> kein Nachspielen"); return 0; }
    { unsigned tw = now_ms(); while (now_ms() - tw < 1500 && !g_natmode && !h->dead) usleep(20000); }
    if (g_natmode) { logm("HMI hat selbst SET_MODE geschickt -> kein Nachspielen noetig"); return 0; }
    logv("HMI-Nachspielen startet, Ausloeser=", g_replay_go ? 1u : 2u, " (1=Video laeuft, 2=10s)", 0);
    g_replaying = 1;
    t0 = now_ms();
    if (access(NOREPLAY, 0) == 0) { logm("HMI-Nachspielen abgeschaltet (kein_replay)"); return 0; }
    static unsigned char sb[8192];
    int fd = open(SEQF, O_RDONLY); if (fd < 0) { logm("keine HMI-Folge aufgezeichnet"); return 0; }
    long n = read(fd, sb, sizeof sb); close(fd);
    long p = 0; unsigned cnt = 0;
    while (p + 12 <= n && cnt < 40) {
        unsigned ev = sb[p] | sb[p+1] << 8 | sb[p+2] << 16 | (unsigned)sb[p+3] << 24;
        unsigned ms = sb[p+4] | sb[p+5] << 8 | sb[p+6] << 16 | (unsigned)sb[p+7] << 24;
        unsigned sz = sb[p+8] | sb[p+9] << 8 | sb[p+10] << 16 | (unsigned)sb[p+11] << 24;
        if (p + 12 + (long)sz > n) break;
        while (now_ms() - t0 < ms + 100 && !h->dead) usleep(20000);
        if (h->dead) { logm("Sitzung beendet -> Nachspielen abgebrochen"); g_replaying = 0; return 0; }
        __sync_fetch_and_add(&g_rpend, 1);
        int r = r_send((int)g_app, (int)g_srv_tid, (int)ev, sb + p + 12, sz);
        if (!r) __sync_fetch_and_sub(&g_rpend, 1);
        logv("HMI nachgespielt ev=", ev, " r=", (unsigned)r);
        p += 12 + sz; cnt++;
    }
    logv("HMI-Folge fertig, Ereignisse=", cnt, 0, 0);
    g_replaying = 0;
    return 0;
}
static void *cbthread(void *x) {
    usleep(50000);
    void (*cb)(void *, void *) = g_cb; void *arg = g_arg;
    logv("rufe AA-Callback mit Schein-Handle, cb=", (unsigned)(size_t)cb, " arg=", (unsigned)(size_t)arg);
    struct waah *h = (struct waah *)x;
    g_replay_go = 0;
    if (h) { long long rt; pthread_create(&rt, 0, replaythread, h); }
    if (cb && h && !h->dead) cb(h, arg);
    logm("AA-Callback zurueck");
    return 0;
}

int aoa_init(const char *p0, void *info, void (*cb)(void *, void *), void *arg, unsigned flags) {
    resolve();
    const char *path = info ? *(const char **)info : 0;
    unsigned dev = info ? ((unsigned *)info)[1] : 0, bus = info ? ((unsigned *)info)[2] : 0;
    char l[300]; char *o = ap(l, "aoa_init pfad="); o = ap(o, path ? path : "(null)");
    o = ap(o, " devno="); o = adec(o, dev); o = ap(o, " busno="); o = adec(o, bus); o = ap(o, " flags="); o = ahex(o, flags);
    *o = 0; logm(l);
    if (!off && path && (seq(path, WAAPATH) || (dev == 120 && bus == 0 && access("/dev/shmem/waa_vphone", 0) == 0))) {
        struct waah *h = g_cur;
        if (!h || h->dead || h->sock < 0) { logm("  WAA: keine TCP-Verbindung mehr -> Fehler 15"); return 15; }
        g_cb = cb; g_arg = arg; g_waa_active = 1;
        long long tid; if (pthread_create(&tid, 0, cbthread, h) != 0) { logm("  WAA: pthread_create fehlgeschlagen"); return 3; }
        logm("  WAA: aoa_init fuer WLAN angenommen (Callback folgt)");
        return 0;
    }
    g_waa_active = 0;
    int r = r_ainit ? r_ainit(p0, info, cb, arg, flags) : 21;
    if (r == 0) { g_usb_active = 1; struct waah *h = g_cur; if (h && !h->dead) { h->dead = 1; int s = h->sock; h->sock = -1; if (s >= 0) close(s); logm("  USB hat Vorrang -> WLAN-Sitzung beendet"); } }
    logv("  echtes aoa_init -> ", (unsigned)r, 0, 0);
    return r;
}

int aoa_bulk_rx(void *h, unsigned ep, unsigned to, void **buf, size_t *len, unsigned fl) {
    if (is_waa(h)) {
        struct waah *w = (struct waah *)h;
        int s = w->sock;
        /* WICHTIG: AA schreibt nach Rueckgabe 10 (Timeout) *len Bytes aus *buf in seine Pipe,
         * wenn *len != 0 (wie libaoa mit Teildaten). Ohne Nullsetzen wuerde der letzte Block
         * doppelt eingespeist -> SSL "bad record mac". Also immer zuerst *len = 0. */
        if (len) *len = 0;
        if (buf) *buf = rxbuf;
        if (w->dead || s < 0) return 19;
        long n = s_recv(s, rxbuf, sizeof rxbuf, 0);
        if (w->dead) return 19;
        if (n > 0) {
            *buf = rxbuf; *len = (size_t)n;
            static unsigned long tot; static unsigned cnt; tot += (unsigned long)n; cnt++;
            if (n_rx < 12) { n_rx++; logbytes("WAA rx: ", rxbuf, (unsigned)(n < 24 ? n : 24)); }
            else if ((cnt & 255) == 0) logv("WAA rx Pakete=", cnt, " Bytes=", (unsigned)tot);
            return 0;
        }
        if (n < 0) {
            /* SO_RCVTIMEO abgelaufen -> wie USB-Timeout melden */
            static unsigned tos; if (++tos < 5) logm("WAA rx: Timeout");
            return 10;
        }
        logm("WAA rx: Handy hat TCP geschlossen -> Fehler 19");
        if (w == g_cur) unpublish("  (Handy getrennt)");
        return 19;
    }
    int r = r_arx ? r_arx(h, ep, to, buf, len, fl) : 21;
    if (n_rx < 6 && r != 10) { n_rx++; logv("echt rx r=", (unsigned)r, " len=", len ? (unsigned)*len : 0); }
    return r;
}

int aoa_bulk_tx(void *h, unsigned ep, unsigned to, void *buf, size_t *len, unsigned fl) {
    if (is_waa(h)) {
        struct waah *w = (struct waah *)h;
        int s = w->sock; if (w->dead || s < 0) return 19;
        const unsigned char *p = (const unsigned char *)buf; size_t left = *len;
        static unsigned long tot; static unsigned cnt; tot += left; cnt++;
        if (n_tx < 12) { n_tx++; logbytes("WAA tx: ", p, (unsigned)(left < 24 ? left : 24)); }
        else if ((cnt & 255) == 0) logv("WAA tx Pakete=", cnt, " Bytes=", (unsigned)tot);
        while (left) {
            long k = s_send(s, p, left, 0);
            if (k <= 0 || w->dead) { logm("WAA tx: send fehlgeschlagen -> Fehler 19"); return 19; }
            p += k; left -= (size_t)k;
        }
        return 0;
    }
    size_t want = len ? *len : 0;
    int r = r_atx ? r_atx(h, ep, to, buf, len, fl) : 21;
    if (n_tx < 6) { n_tx++; logv("echt tx r=", (unsigned)r, " len=", (unsigned)want); }
    return r;
}

int aoa_shutdown(void) {
    resolve();
    if (g_waa_active) {
        struct waah *h = g_cur;
        logm("aoa_shutdown (WLAN-Sitzung) -> Handle ungueltig, Socket zu");
        unpublish("  (Sitzungsende)");
        if (h) { h->dead = 1; int s = h->sock; h->sock = -1; if (s >= 0) close(s); }
        g_waa_active = 0;
        return 0;
    }
    logm("aoa_shutdown (USB)"); g_usb_active = 0;
    return r_asd ? r_asd() : 0;
}

/* ---------- WLAN-Lauscher ---------- */
static unsigned char e4[4096], e17[8192];
static void unpublish(const char *why) {
    if (access(DIR_W "weg_g", 0) == 0) { unlink("/dev/shmem/waa_vphone"); if (g_published) { g_published = 0; logm("WAA: Weg G - virtuelles Handy abgezogen"); logm(why); } return; }
    if (!g_published || !r_publish || g_n4pub < 0x1b0) return;
    g_published = 0;
    g_e4pub[8] = 1; g_e4pub[9] = 0; g_e4pub[10] = 0; g_e4pub[11] = 0;   /* Status 1 = entfernt */
    g_e4pub[0x14] = g_vaoa_fw ? 11 : 5;                                     /* wie beim Kabel: im AOA-Modus 1/11 */
    g_injecting = 1;
    int r = r_publish(0x4df, g_e4pub, (size_t)g_n4pub);
    g_injecting = 0;
    logv("WAA: Geraet bei AppConnect abgemeldet (Publish 0x4df Status 1) r=", (unsigned)r, 0, 0); logm(why);
}
#define VDEV 7u
#define VUID 0x57414131u
static void inject(void) {
    int n4 = load(EV4DF, e4, sizeof e4), n17 = load(EV170F, e17, sizeof e17);
    if (n4 < 0x1f8 || n17 <= 0) { logv("WAA: keine Kabel-Aufzeichnung (4df=", (unsigned)n4, " 170f=", (unsigned)n17); logm("  -> erst einmal per Kabel verbinden!"); return; }
    if (g_srv_tid < 0 || g_app < 0) { logm("WAA: Server-Thread unbekannt"); return; }
    /* Geraetesatz wie MediaHandler, aber eigenes Geraet: Nr. 7, uid "WAA1", Pfad /dev/waa0, zuerst Android (Medientyp 5).
       MirrorLinkApp (mit waa_ml2) fuehrt dann selbst: Liste -> HMI verbindet -> Umschalten -> AOA -> AA-Start. */
    for (int i = 0; i < 0x58; i++) e4[0x1a0 + i] = 0;
    const char *wp = WAAPATH; for (int i = 0; wp[i]; i++) e4[0x1a0 + i] = (unsigned char)wp[i];
    e4[4] = VDEV; e4[5] = e4[6] = e4[7] = 0;
    e4[8] = 4; e4[9] = e4[10] = e4[11] = 0;
    e4[0x14] = 5; e4[0x15] = e4[0x16] = e4[0x17] = 0;
    e4[0x19c] = (unsigned char)VUID; e4[0x19d] = (unsigned char)(VUID >> 8); e4[0x19e] = (unsigned char)(VUID >> 16); e4[0x19f] = (unsigned char)(VUID >> 24);
    g_nat170f = 0; g_natmode = 0; g_vaoa_fw = 0;
    for (int i = 0; i < n4 && i < (int)sizeof g_e4pub; i++) g_e4pub[i] = e4[i];
    g_n4pub = n4;
    if (access(DIR_W "weg_g", 0) == 0) {
        /* Weg G: das virtuelle Handy steckt der MediaHandler-Shim ein; MH/ML/HMI machen den Rest */
        int fd = open("/dev/shmem/waa_vphone", O_WRONLY | 0x100, 0644); if (fd >= 0) close(fd);
        g_published = 1; logm("WAA: Weg G - virtuelles Handy am USB-Stack des MediaHandlers eingesteckt");
        unsigned tg = now_ms();
        while (now_ms() - tg < 15000 && !g_nat170f && g_published) usleep(50000);
        logv("WAA: Weg G - Start vom Radio=", (unsigned)g_nat170f, " nach ms=", now_ms() - tg);
        if (!g_nat170f) unpublish("  (Weg G: kein Start in 15 s)");
        return;
    }
    if (!r_publish || g_usb_active) { logm("WAA: kein Publish moeglich / USB aktiv"); return; }
    g_injecting = 1;
    int a = r_publish(0x4df, e4, (size_t)n4);
    g_injecting = 0; g_published = 1;
    logv("WAA: WLAN-Geraet angemeldet (0x4df Geraet 7, 4/5) r=", (unsigned)a, 0, 0);
    unsigned t0 = now_ms();
    while (now_ms() - t0 < 8000 && !g_nat170f && g_published) usleep(50000);
    if (g_nat170f) { logv("WAA: Radio hat Android Auto selbst gestartet nach ms=", now_ms() - t0, " ueber AOA-Umschaltung=", (unsigned)g_vaoa_fw); return; }
    if (!g_published) return;
    logv("WAA: nach 8 s kein Start vom Radio (AOA gesehen=", (unsigned)g_vaoa_fw, ") -> Notloesung: eigenes 0x170f", 0);
    g_injecting = 1;
    if (!g_vaoa_fw) {
        /* AA merkt sich den Pfad nur bei 0x4df Status 4 + Medientyp 11 (Server::onMessage 0x110b28).
           Ohne AOA-Meldung wuerde aoa_init einen alten USB-Pfad nehmen -> darum nur an AA selbst schicken. */
        e4[8] = 4; e4[0x14] = 11;
        int c = r_send((int)g_app, (int)g_srv_tid, 0x4df, e4, (size_t)n4);
        logv("WAA: 0x4df 4/11 (/dev/waa0) nur an AA geschickt -> ", (unsigned)c, 0, 0);
        usleep(100000);
    }
    int b = r_send((int)g_app, (int)g_srv_tid, 0x170f, e17, (size_t)n17);
    logv("WAA: eigenes SAL_Send 0x170f -> ", (unsigned)b, " groesse=", (unsigned)n17);
    usleep(500000); g_injecting = 0;
}

static void *listener(void *x) {
    (void)x;
    resolve();
    int ls = -1;
    for (int tries = 0; tries < 120 && ls < 0; tries++) {
#ifndef HOST_LINUX
        setenv("SOCK", "/dev/d_ugzzf", 1);
#endif
        ls = s_socket(AF_INET, SOCK_STREAM, 0);
#ifndef HOST_LINUX
        unsetenv("SOCK");
#endif
        if (ls < 0) { usleep(1000000); continue; }
        int one = 1; s_setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        struct sin a; unsigned char *z = (unsigned char *)&a; for (unsigned i = 0; i < sizeof a; i++) z[i] = 0;
#ifndef HOST_LINUX
        a.len = sizeof a;
#endif
        a.fam = AF_INET; a.port = (unsigned short)(((PORT & 0xff) << 8) | ((PORT >> 8) & 0xff));
        if (s_bind(ls, &a, sizeof a) != 0 || s_listen(ls, 2) != 0) { close(ls); ls = -1; usleep(2000000); }
    }
    if (ls < 0) { logm("WAA: Lauscher 5288 nicht moeglich"); return 0; }
    g_ls = ls; logm("WAA: Lauscher 5288 bereit (WLAN-Stack)");
    for (;;) {
        struct sin pa; unsigned pl = sizeof pa;
        int c = s_accept(ls, &pa, &pl);
        if (c < 0) { usleep(200000); continue; }
        unsigned char *ib = (unsigned char *)&pa.addr;
        char l[120]; char *o = ap(l, "WAA: !!! Handy per WLAN verbunden von ");
        for (int i = 0; i < 4; i++) { o = adec(o, ib[i]); *o++ = i < 3 ? '.' : ' '; }
        *o = 0; logm(l);
        if (off) { logm("  Notaus aktiv -> schliesse"); close(c); continue; }
        if (g_usb_active) { logm("  USB-Sitzung aktiv -> WLAN abgewiesen (USB hat Vorrang)"); close(c); continue; }
        int one = 1; s_setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        struct tv tv = {1, 0}; s_setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        struct tv tw = {5, 0}; s_setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tw, sizeof tw);
        struct waah *old = g_cur;
        struct waah *nh = &g_h[g_hn++ & 7];
        nh->magic = 0x57414130; nh->dead = 0; nh->sock = c;
        g_cur = nh; g_sock = c;
        if (old) { unpublish("  (neue Verbindung)"); old->dead = 1; int os = old->sock; old->sock = -1; if (os >= 0) close(os); logm("  alte WLAN-Sitzung beendet (eigenes Handle)"); }
        inject();
    }
    return 0;
}

/* Dauerbetrieb: Startzaehler der Launcher zuruecksetzen, wenn das System 120 s stabil laeuft.
   (Launcher zaehlen jeden Start hoch; ab 3 ohne Zuruecksetzen -> Original.) */
static void *stabilwache(void *x) {
    (void)x;
    for (int i = 0; i < 120; i++) usleep(1000000);
    unlink(DIR_W "start_aa"); unlink(DIR_W "start_ps"); unlink(DIR_W "start_ml"); unlink(DIR_W "start_mh");
    logm("Dauerbetrieb: 120 s stabil -> Startzaehler zurueckgesetzt");
    return 0;
}
__attribute__((constructor)) static void waa_aa_ctor(void) {
    unsetenv("LD_PRELOAD");
    off = access(AUS, 0) == 0;
    g_dauer = access(DIR_W "dauer", 0) == 0;
    if (g_dauer) rename(LOGF, DIR_W "aa_vorher.log");   /* je Start nur ein Protokoll, das vorige bleibt */
    logm(off ? "=== waa_aa geladen (NOTAUS: nur durchreichen) ===" : "=== waa_aa geladen (aa7: Bruecke + Geraet 7 ueber MirrorLinkApp/HMI wie Kabel + Fallbacks) ===");
    resolve();
    if (!off) { long long tid; if (pthread_create(&tid, 0, listener, 0) != 0) logm("FEHLER: Lauscher-Thread"); }
    if (!off && access(DIR_W "dauer", 0) == 0) { long long t2; pthread_create(&t2, 0, stabilwache, 0); }
}
