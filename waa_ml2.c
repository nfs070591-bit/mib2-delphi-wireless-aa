/*
 * waa_ml2.c - aktive Ergaenzung fuer MirrorLinkApp (Delphi P0231D), per LD_PRELOAD.
 *
 * Idee: nichts nachbauen, sondern die vorhandene Logik des Radios benutzen.
 * Die AA-Bruecke meldet das WLAN-Handy wie ein USB-Geraet an (0x4df, Geraet VDEV, uid VUID,
 * Pfad /dev/waa0). MirrorLinkApp verarbeitet das mit eigenem Code. Nur die beiden Fragen an den
 * MediaHandler, die dieser fuer ein WLAN-Geraet nicht beantworten kann, beantworten wir hier:
 *   0x4cd REQUEST_ADVANCED_DEVICE_CONFIG {3,VDEV} -> Antwort 0x4cf (Aufbau wie MediaHandler 0x12539c)
 *   0x4d9 REQUEST_DEVICE_SWITCH_TO_AOA   {3,VDEV} -> 0x4df Status 1/Medientyp 5, dann 4/11 (wie beim Kabel)
 * Alles andere geht unveraendert durch. Die Seriennummer im 0x4cf ist die USB-Seriennummer des
 * eigenen Handys (aus einer Kabelsitzung gelernt) -> HMI kennt das Geraet ("[USB_ID=...]") und
 * verbindet es wie gewohnt automatisch mit Android Auto (DSIHandler: letztes Geraet, Methode 8).
 * Protokoll: ml.log; Nutzdaten je Ereignis ml_rx_/ml_tx_/ml_pub_XXXX.bin (wie waa_ml passiv).
 */
#include <stddef.h>
int open(const char *path, int flags, ...);
long write(int fd, const void *buf, unsigned long n);
long read(int fd, void *buf, unsigned long n);
int close(int fd);
void *dlsym(void *handle, const char *name);
void *dlopen(const char *path, int mode);
int unsetenv(const char *name);
int usleep(unsigned us);
int pthread_create(void *t, const void *attr, void *(*fn)(void *), void *arg);
int rename(const char *a, const char *b);
int access(const char *p, int m);
struct tspec { long sec, nsec; };
int clock_gettime(int id, struct tspec *t);
#define RTLD_NOW 2
#define O_RDONLY 0x0
#define O_WRONLY 0x1
#define O_TRUNC 0x200
#define O_APPEND 0x8
#define O_CREAT 0x100
#ifndef DIR_W
#define DIR_W "/extbin/apps/waa/"
#endif
#define LOGF DIR_W "ml.log"
#define PHONEF DIR_W "ml_phone.bin"        /* gelernt aus Kabelsitzung */
#define PHONEDEF DIR_W "ml_phone_def.bin"  /* Vorgabe (vom Skript) */
#define AUSF DIR_W "ml_aus"                /* vorhanden -> nur passiv */
#define NOAUTOF DIR_W "ml_kein_auto"       /* vorhanden -> keine Reserve-Verbindung */
#define AUTO_MS 6000u
#ifdef HOST_LINUX
#define XSALLIB "libxsal_mock.so"
#define MSG_EV 0x10
#define MSG_DATA 0x8
#else
#define XSALLIB "libXSAL.so"
#define MSG_EV 0xc
#define MSG_DATA 0x8
#endif
#define MH_APP 16
#define VDEV 7u
#define VUID 0x57414131u
#define CFG_SZ 364
#define DEV_SZ 504

static const char hx[] = "0123456789abcdef";
static volatile int lk; static unsigned logged; static int g_dauer;
static unsigned now_ms(void) { struct tspec t; clock_gettime(0, &t); return (unsigned)(t.sec * 1000 + t.nsec / 1000000); }
static void lock(void) { while (__sync_lock_test_and_set(&lk, 1)) usleep(100); }
static void unlock(void) { __sync_lock_release(&lk); }
static void logs(const char *s) {
    if (logged > (g_dauer ? 100000u : 600000u)) return;
    int fd = open(LOGF, O_WRONLY | O_APPEND | O_CREAT, 0644); if (fd < 0) return;
    unsigned n = 0; while (s[n]) n++; write(fd, s, n); close(fd); logged += n;
}
static void logm(const char *s) { char l[200]; unsigned i = 0; while (s[i] && i < 196) { l[i] = s[i]; i++; } l[i++] = '\n'; l[i] = 0; lock(); logs(l); unlock(); }
static char *ap(char *o, const char *s) { while (*s) *o++ = *s++; return o; }
static char *ahex(char *o, unsigned v, int dig) { for (int i = (dig - 1) * 4; i >= 0; i -= 4) *o++ = hx[(v >> i) & 15]; return o; }
static char *adec(char *o, unsigned v) { char t[12]; int i = 0; do { t[i++] = (char)('0' + v % 10); v /= 10; } while (v); while (i) *o++ = t[--i]; return o; }
static void line(const char *dir, unsigned ev, unsigned a, unsigned b, const unsigned char *d, unsigned sz) {
    char l[420]; char *o = adec(l, now_ms()); *o++ = ' '; o = ap(o, dir); o = ap(o, " ev=0x"); o = ahex(o, ev, 4);
    o = ap(o, " a="); o = adec(o, a); o = ap(o, " t="); o = adec(o, b); o = ap(o, " n="); o = adec(o, sz); *o++ = ' ';
    for (unsigned i = 0; d && i < sz && i < 160; i++) { *o++ = hx[d[i] >> 4]; *o++ = hx[d[i] & 15]; }
    *o++ = '\n'; *o = 0; lock(); logs(l); unlock();
}
static void logv(const char *s, unsigned v) { char l[200]; char *o = ap(l, s); o = adec(o, v); *o = 0; logm(l); }
static void save(const char *pfx, unsigned ev, const unsigned char *d, unsigned sz) {
    if (!d || !sz || sz > 8192) return;
    char fn[80]; char *o = ap(fn, DIR_W); o = ap(o, pfx); o = ahex(o, ev, 4); o = ap(o, ".bin"); *o = 0;
    int fd = open(fn, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd < 0) return; write(fd, d, sz); close(fd);
}
static int loadf(const char *fn, unsigned char *b, int max) {
    int fd = open(fn, O_RDONLY); if (fd < 0) return -1;
    int n = 0; for (;;) { long r = read(fd, b + n, (unsigned long)(max - n)); if (r <= 0) break; n += (int)r; if (n >= max) break; }
    close(fd); return n;
}
static int savef(const char *fn, const unsigned char *b, int n) {
    int fd = open(fn, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd < 0) return -1;
    long w = write(fd, b, (unsigned long)n); close(fd); return w == n ? 0 : -1;
}
static unsigned rd32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }
static void wr32(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
static void mcpy(unsigned char *d, const unsigned char *s, unsigned n) { while (n--) *d++ = *s++; }
static void mset(unsigned char *d, unsigned char v, unsigned n) { while (n--) *d++ = v; }

typedef const void *(*f_recv)(void);
typedef int (*f_send)(int, int, int, const void *, size_t);
typedef int (*f_pub)(int, const void *, size_t);
typedef int (*f_id)(void);
static f_recv r_recv; static f_send r_send; static f_pub r_pub; static f_id r_appid, r_tid;
static int g_passiv;
static void resolve(void) {
    static int done; if (done) return; done = 1;
    void *x = dlopen(XSALLIB, RTLD_NOW);
    if (x) {
        r_recv = (f_recv)dlsym(x, "SAL_Receive"); r_send = (f_send)dlsym(x, "SAL_Send"); r_pub = (f_pub)dlsym(x, "SAL_Publish");
        r_appid = (f_id)dlsym(x, "SAL_Get_App_Id"); r_tid = (f_id)dlsym(x, "SAL_Get_Thread_Id");
    }
    if (!r_recv || !r_send || !r_pub || !r_appid || !r_tid) { g_passiv = 1; logm("FEHLER: XSAL-Funktionen fehlen -> nur passiv"); }
}
static int noisy(unsigned ev) { return ev == 0x1280 || ev == 0x127f || ev == 1; }

/* ---- Zustand ---- */
static unsigned char g_v4df[DEV_SZ]; static volatile int g_vvalid;   /* letzte 0x4df des WLAN-Geraets */
static unsigned char g_phone[CFG_SZ]; static int g_phone_ok;         /* Profil des eigenen Handys */
struct cfgc { unsigned dev; unsigned char d[CFG_SZ]; int used; };
static struct cfgc g_cache[4];                                       /* letzte 0x4cf je echtem Geraet */
static volatile int g_ctrl_tid = -1, g_ctrl_app = -1;               /* Thread von MirrorLinkControl */
static volatile int g_conn_seen, g_auto_run, g_listed, g_vaoa;
/* Reserve (Weg B light): Verbindet die HMI das Geraet nicht selbst (z. B. fremde Seriennummer -> HMI
   verbindet neue Android-Geraete nie automatisch), loest waa_ml2 nach AUTO_MS selbst
   EV_MIRRORLINKAPP_CONNECT_ANDROIDAUTO_DEVICE aus. Simulation: SUSmartphoneIntegration meldet der HMI
   danach STARTED fuer dieses Geraet (0x130698 mit uid, 2, 8) -> HMI wechselt in den AA-Kontext. */
static void *autoconn(void *x) {
    (void)x;
    unsigned t0 = now_ms();
    while (now_ms() - t0 < AUTO_MS) { usleep(100000); if (g_conn_seen || !g_vvalid) { g_auto_run = 0; return 0; } }
    if (!g_conn_seen && g_vvalid && g_ctrl_tid >= 0) {
        unsigned char b[8]; wr32(b, VUID); wr32(b + 4, 8);
        int r = r_send(g_ctrl_app, g_ctrl_tid, 0x1511, b, 8);
        logv("Reserve: HMI hat nicht verbunden -> CONNECT_ANDROIDAUTO_DEVICE selbst ausgeloest r=", (unsigned)r);
    }
    g_auto_run = 0; return 0;
}
static void start_auto(void) {
    if (g_auto_run || g_conn_seen) return;
    { int fd = open(NOAUTOF, O_RDONLY); if (fd >= 0) { close(fd); logm("Reserve abgeschaltet (ml_kein_auto)"); return; } }
    g_auto_run = 1; static unsigned long th[4];
    if (pthread_create(th, 0, autoconn, 0) != 0) { g_auto_run = 0; logm("Reserve: Thread nicht startbar"); }
}

static void phone_load(void) {
    unsigned char b[CFG_SZ];
    if (loadf(PHONEF, b, CFG_SZ) == CFG_SZ) { mcpy(g_phone, b, CFG_SZ); g_phone_ok = 2; logm("Handy-Profil: gelernt (Kabel)"); return; }
    if (loadf(PHONEDEF, b, CFG_SZ) == CFG_SZ) { mcpy(g_phone, b, CFG_SZ); g_phone_ok = 1; logm("Handy-Profil: Vorgabe"); return; }
    /* Notfall: Android-Geraet ohne Seriennummer (HMI fragt dann einmal nach) */
    mset(g_phone, 0, CFG_SZ); wr32(g_phone + 8, 0x6860); wr32(g_phone + 0xc, 0x04e8);
    const char *m = "SAMSUNG", *p = "Wireless AA";
    for (int i = 0; m[i]; i++) g_phone[0x14 + i] = (unsigned char)m[i];
    for (int i = 0; p[i]; i++) g_phone[0x65 + i] = (unsigned char)p[i];
    g_phone_ok = 0; logm("Handy-Profil: keins (ohne Seriennummer)");
}

/* 0x4cf genau wie MediaHandler (0x12539c) aus Geraetesatz + Handyprofil */
static void build_cfg(unsigned char *o) {
    mset(o, 0, CFG_SZ);
    wr32(o + 0x00, rd32(g_v4df + 0x00));          /* Kategorie (3 = USB) */
    wr32(o + 0x04, rd32(g_v4df + 0x04));          /* Geraetenummer */
    wr32(o + 0x08, rd32(g_phone + 0x08) & 0xffff);/* Produkt-ID */
    wr32(o + 0x0c, rd32(g_phone + 0x0c) & 0xffff);/* Vendor-ID */
    wr32(o + 0x10, g_phone[0x10]);                /* Klassencode */
    mcpy(o + 0x14, g_phone + 0x14, 80);           /* Hersteller */
    mcpy(o + 0x65, g_phone + 0x65, 80);           /* Produkt (Name in der Liste) */
    mcpy(o + 0xb6, g_phone + 0xb6, 80);           /* Seriennummer (-> [USB_ID=...]) */
    o[0x14 + 79] = 0; o[0x65 + 79] = 0; o[0xb6 + 79] = 0;
    wr32(o + 0x108, 1);
    mcpy(o + 0x10c, g_v4df + 0x194, 5);           /* Bus-Angaben wie 0x4df */
    wr32(o + 0x114, rd32(g_v4df + 0x19c));        /* unique id */
    for (int i = 0; i < CFG_SZ - 0x118 - 1 && g_v4df[0x1a0 + i]; i++) o[0x118 + i] = g_v4df[0x1a0 + i];
}
static void pub_dev(unsigned st, unsigned mt) {
    unsigned char b[DEV_SZ]; mcpy(b, g_v4df, DEV_SZ); wr32(b + 8, st); wr32(b + 0x14, mt);
    int r = r_pub(0x4df, b, DEV_SZ);
    char l[120]; char *o = ap(l, "  -> Publish 0x4df Geraet 7 Status "); o = adec(o, st); o = ap(o, " Medientyp "); o = adec(o, mt); o = ap(o, " r="); o = adec(o, (unsigned)r); *o = 0; logm(l);
}

const void *SAL_Receive(void) {
    resolve();
    const unsigned char *m = r_recv ? (const unsigned char *)r_recv() : 0;
    if (m) {
        unsigned ev = m[MSG_EV] | (m[MSG_EV + 1] << 8);
        unsigned sz = rd32(m + 4);
        const unsigned char *d = *(const unsigned char *const *)(m + MSG_DATA);
        if (!g_dauer && !noisy(ev)) { line("RX", ev, m[0x12], 0, d, sz); save("ml_rx_", ev, d, sz); }
        if (d && ev == 0x4df && sz >= DEV_SZ && rd32(d) == 3) {
            unsigned dev = rd32(d + 4), st = rd32(d + 8), mt = rd32(d + 0x14), uid = rd32(d + 0x19c);
            if (uid == VUID && dev == VDEV) {
                if (st == 4 && mt == 5) { mcpy(g_v4df, d, DEV_SZ); g_vvalid = 1; g_conn_seen = 0; g_listed = 0; g_vaoa = 0; logm("WLAN-Geraet angemeldet (0x4df 4/5)"); }
                else if (st == 1 && mt == 11) { g_vvalid = 0; g_vaoa = 0; logm("WLAN-Geraet abgemeldet (1/11)"); }
            } else if (st == 4 && mt == 11) {
                /* echtes Handy im AA-Modus: dessen Advanced-Config ist das Profil */
                for (int i = 0; i < 4; i++) if (g_cache[i].used && g_cache[i].dev == dev) {
                    if (savef(PHONEF, g_cache[i].d, CFG_SZ) == 0) { mcpy(g_phone, g_cache[i].d, CFG_SZ); g_phone_ok = 2; logm("Handy-Profil aus Kabelsitzung gelernt"); }
                    break;
                }
                if (g_vvalid && !g_passiv) { logm("echtes USB-Handy -> WLAN-Geraet abmelden (USB hat Vorrang)"); pub_dev(1, g_vaoa ? 11 : 5); g_vvalid = 0; g_vaoa = 0; }
            }
        }
        if (d && ev == 0x1511 && sz >= 4 && rd32(d) == VUID) { g_conn_seen = 1; logm("Verbinden fuer WLAN-Geraet laeuft (0x1511)"); }
        if (d && ev == 0x4cf && sz >= CFG_SZ && rd32(d + 0x114) != VUID) {
            unsigned dev = rd32(d + 4); int k = -1;
            for (int i = 0; i < 4; i++) if (g_cache[i].used && g_cache[i].dev == dev) k = i;
            if (k < 0) for (int i = 0; i < 4; i++) if (!g_cache[i].used) { k = i; break; }
            if (k < 0) k = 0;
            g_cache[k].used = 1; g_cache[k].dev = dev; mcpy(g_cache[k].d, d, CFG_SZ);
        }
    }
    return m;
}

int SAL_Send(int app, int tid, int ev, const void *dv, size_t n) {
    resolve();
    const unsigned char *d = (const unsigned char *)dv;
    if (!g_dauer && !noisy((unsigned)ev)) { line("TX", (unsigned)ev, (unsigned)app, (unsigned)tid, d, (unsigned)n); save("ml_tx_", (unsigned)ev, d, (unsigned)n); }
    if (!g_passiv && ev == 0x150c && d && n >= 8 && g_vvalid && !g_listed) {
        /* EV_MIRRORLINKAPP_UPDATE_DEVICE_LIST: Anzahl, dann je Geraet uid ... */
        for (size_t i = 4; i + 4 <= n; i++) if (rd32(d + i) == VUID) { g_listed = 1; logm("WLAN-Geraet steht in der Liste fuer die HMI"); start_auto(); break; }
    }
    if (!g_passiv && app == MH_APP && d && n >= 8 && rd32(d) == 3 && rd32(d + 4) == VDEV && g_vvalid) {
        if (ev == 0x4cd) {
            unsigned char c[CFG_SZ]; build_cfg(c);
            g_ctrl_app = r_appid(); g_ctrl_tid = r_tid();
            int r = r_send(r_appid(), r_tid(), 0x4cf, c, CFG_SZ);
            logv("0x4cd fuer WLAN-Geraet beantwortet: 0x4cf an eigenen Thread r=", (unsigned)r);
            if (!g_dauer) save("ml_inj_", 0x4cf, c, CFG_SZ);
            return 1;
        }
        if (ev == 0x4d9) {
            logm("0x4d9 SWITCH_TO_AOA fuer WLAN-Geraet: Umschalten wie beim Kabel melden");
            pub_dev(1, 5); pub_dev(4, 11); g_vaoa = 1;
            return 1;
        }
        logv("Anfrage an MediaHandler fuer WLAN-Geraet abgefangen, ev=", (unsigned)ev);
        return 1;
    }
    return r_send ? r_send(app, tid, ev, dv, n) : 0;
}
int SAL_Publish(int ev, const void *d, size_t n) {
    resolve();
    if (!g_dauer && !noisy((unsigned)ev)) { line("PUB", (unsigned)ev, 0, 0, (const unsigned char *)d, (unsigned)n); save("ml_pub_", (unsigned)ev, (const unsigned char *)d, (unsigned)n); }
    return r_pub ? r_pub(ev, d, n) : 0;
}
__attribute__((constructor)) static void waa_ml_ctor(void) {
    unsetenv("LD_PRELOAD");
    g_dauer = access(DIR_W "dauer", 0) == 0;
    if (g_dauer) rename(LOGF, DIR_W "ml_vorher.log");
    logm("=== waa_ml2 geladen (MirrorLinkApp: WLAN-Geraet ueber vorhandene Logik) ===");
    resolve();
    { int fd = open(AUSF, O_RDONLY); if (fd >= 0) { close(fd); g_passiv = 1; logm("ml_aus vorhanden -> nur passiv"); } }
    phone_load();
}
