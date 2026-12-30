/*
 * devctl_spp7.c - Stufe spp7: komplette Bluetooth-Uebergabe fuer kabelloses Android Auto.
 *
 * Laeuft (wie spp6b) per LD_PRELOAD im GEPATCHTEN PhoneServer (EnabledProfiles=0x427 -> SPP echt an,
 * Maske 0x13db). Zusaetzlich zu spp6b:
 *   1. SPP-Freigabe erzwingen: PhoneServers Antwort 0402 (Funktion 1) -> accept=1.
 *      Antwortet PhoneServer gar nicht, senden wir nach 3 WR selbst die Annahme.
 *   2. SPP-Verbindung (0407, Funktion 1, Status 00/80) -> sofort WifiStartRequest (IP, Port)
 *      ueber 0x6200 [inst][len BE][AA-Frame].
 *   3. 0x6300-Daten (SPP RX) vom PhoneServer fernhalten (verschlucken), AA-Frames parsen;
 *      WifiInfoRequest (id 2) -> WifiInfoResponse (id 3: SSID, Passwort, BSSID, WPA2=8, STATIC=0).
 *   4. 0x6302 (Fluss) und 0x6200-CFM (nur bei Fehler) ebenfalls verschlucken und loggen.
 * Protokoll/Frames nach WirelessBridge aa_bootstrap.c / aa_boot_sm.c (MIT).
 * WLAN-Daten aus WLAN_CFG (key=value: ip, port, ssid, key, bssid). Fehlt die Datei -> keine Uebergabe.
 */
#include <stddef.h>
int open(const char *path, int flags, ...);
int access(const char *path, int mode);
long write(int fd, const void *buf, unsigned long n);
long read(int fd, void *buf, unsigned long n);
int close(int fd);
void *dlsym(void *handle, const char *name);
void *dlopen(const char *path, int mode);
int unsetenv(const char *name);

#define RTLD_NOW 2
#define O_RDONLY 0x0
#define O_WRONLY 0x1
#define O_APPEND 0x8
#define O_CREAT 0x100
#define WR 0x80010501
#define RD 0x40010502
#ifndef LOGF
#define LOGF "/extbin/apps/waa/hifspp9.log"
#endif
#ifndef WLAN_CFG
#define WLAN_CFG "/extbin/apps/waa/waa_wlan.cfg"
#endif
#define MAXB (4u * 1024u * 1024u)

typedef int (*devctl_t)(int, int, void *, size_t, int *);
static devctl_t real;
static char buf[8192];
static unsigned used, total, entries;
static int stop;
static const char hx[] = "0123456789abcdef";
static volatile int lk;
static volatile int inject_armed, injected;
static volatile int g_fd = -1;

/* AA-UUID-Set Frame (opcode 0x6205) wie spp6b */
/* spp8: AA-UUID in BEIDE Felder (erstes + Dienst), Block 34 B. [inst 00][len 0022][03 AA][03 AA] */
static unsigned char G6205[41] = {0x05,0x62,0x25,0x00, 0x00, 0x00,0x22,
    0x03, 0x4d,0xe1,0x7a,0x00,0x52,0xcb,0x11,0xe6,0xbd,0xf4,0x08,0x00,0x20,0x0c,0x9a,0x66,
    0x03, 0x4d,0xe1,0x7a,0x00,0x52,0xcb,0x11,0xe6,0xbd,0xf4,0x08,0x00,0x20,0x0c,0x9a,0x66};
static volatile int early_armed, early_done;

/* ---------- WLAN-Konfiguration ---------- */
static char c_ip[32], c_ssid[40], c_key[72], c_bssid[24];
static unsigned c_port, c_ok;

/* ---------- Uebergabe-Zustand ---------- */
static volatile int auth_pending, auth_wrs;
static unsigned char auth_addr[6];
static volatile int spp_up, start_sent, info_sent;
static volatile unsigned spp_inst;
static unsigned char rxb[1024];
static unsigned rx_used;

/* ---------- Logging (wie spp6b) ---------- */
static void flush_(void) {
    if (!used) return;
    int fd = open(LOGF, O_WRONLY | O_APPEND | O_CREAT, 0644);
    if (fd >= 0) { write(fd, buf, used); close(fd); }
    total += used; used = 0;
    if (total > MAXB) stop = 1;
}
static void put(char c) { if (used < sizeof buf) buf[used++] = c; }
static void puth(unsigned v, int n) { while (n--) put(hx[(v >> (n * 4)) & 15]); }
static void rec(char dir, const unsigned char *p, int len) {
    if (stop || !p || len < 4) return;
    if (__sync_lock_test_and_set(&lk, 1)) return;
    unsigned op = p[0] | (p[1] << 8), l = p[2] | (p[3] << 8);
    int full = ((op >> 8) >= 1 && (op >> 8) <= 4) || (op >> 8) == 0x62 || (op >> 8) == 0x63;
    int n = len - 4; if (n > (full ? 512 : 12)) n = full ? 512 : 12; if (n > (int)l) n = l; if (n < 0) n = 0;
    if (used > sizeof buf - (unsigned)(2 * n + 24)) flush_();
    put(dir); put(' '); puth(op, 4); put(' '); puth(l, 4); put(' ');
    for (int i = 0; i < n; i++) puth(p[4 + i], 2);
    put('\n');
    if (++entries % 32 == 0) flush_();
    __sync_lock_release(&lk);
}
static void mark(const char *s) {
    if (__sync_lock_test_and_set(&lk, 1)) return;
    if (used > sizeof buf - 96) flush_();
    put('#'); put(' '); while (*s) put(*s++); put('\n');
    flush_();   /* Uebergabe-Schritte sofort sichern */
    __sync_lock_release(&lk);
}
static void markn(const char *s, unsigned v) {
    char t[80]; int i = 0;
    while (*s && i < 60) t[i++] = *s++;
    t[i++] = '0'; t[i++] = 'x';
    for (int k = 7; k >= 0; k--) t[i++] = hx[(v >> (k * 4)) & 15];
    t[i] = 0;
    mark(t);
}

/* ---------- Konfig lesen ---------- */
static int streq_n(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return 0; return 1; }
static void cpyval(char *dst, int cap, const char *src, int n) {
    int i = 0; while (i < n && i < cap - 1) { dst[i] = src[i]; i++; } dst[i] = 0;
}
static void load_cfg(void) {
    static char f[512];
    int fd = open(WLAN_CFG, O_RDONLY, 0);
    if (fd < 0) { mark("WLAN-Konfig fehlt -> keine Uebergabe"); return; }
    long n = read(fd, f, sizeof f - 1); close(fd);
    if (n <= 0) { mark("WLAN-Konfig leer"); return; }
    f[n] = 0;
    int i = 0;
    while (i < n) {
        int s = i; while (i < n && f[i] != '\n' && f[i] != '\r') i++;
        int e = i; while (i < n && (f[i] == '\n' || f[i] == '\r')) i++;
        int eq = s; while (eq < e && f[eq] != '=') eq++;
        if (eq >= e) continue;
        int kl = eq - s, vs = eq + 1, vl = e - vs;
        if (kl == 2 && streq_n(f + s, "ip", 2)) cpyval(c_ip, sizeof c_ip, f + vs, vl);
        else if (kl == 4 && streq_n(f + s, "ssid", 4)) cpyval(c_ssid, sizeof c_ssid, f + vs, vl);
        else if (kl == 3 && streq_n(f + s, "key", 3)) cpyval(c_key, sizeof c_key, f + vs, vl);
        else if (kl == 5 && streq_n(f + s, "bssid", 5)) cpyval(c_bssid, sizeof c_bssid, f + vs, vl);
        else if (kl == 4 && streq_n(f + s, "port", 4)) {
            unsigned p = 0; for (int k = 0; k < vl; k++) if (f[vs + k] >= '0' && f[vs + k] <= '9') p = p * 10 + (f[vs + k] - '0');
            c_port = p;
        }
    }
    if (!c_port) c_port = 5288;
    if (c_ip[0] && c_ssid[0]) { c_ok = 1; mark("WLAN-Konfig geladen (ip/ssid/key/bssid; Passwort nicht geloggt)"); }
    else mark("WLAN-Konfig unvollstaendig -> keine Uebergabe");
}

/* ---------- AA-Frame-Encoder (nach WirelessBridge aa_bootstrap.c) ---------- */
struct wtr { unsigned char *p; unsigned used, cap, failed; };
static void wb(struct wtr *w, unsigned v) { if (w->used >= w->cap) { w->failed = 1; return; } w->p[w->used++] = (unsigned char)v; }
static void wvar(struct wtr *w, unsigned v) { while (v >= 128) { wb(w, (v & 127) | 128); v >>= 7; } wb(w, v); }
static unsigned slen(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static void wstr(struct wtr *w, unsigned field, const char *s) {
    unsigned n = slen(s); wvar(w, (field << 3) | 2); wvar(w, n);
    for (unsigned i = 0; i < n; i++) wb(w, (unsigned char)s[i]);
}
/* AA-Frame [len BE][id BE][payload] ab off in out; liefert Gesamtlaenge des AA-Frames */
static unsigned aa_finish(unsigned char *aa, struct wtr *w, unsigned id) {
    if (w->failed || w->used < 4) return 0;
    unsigned pl = w->used - 4;
    aa[0] = (unsigned char)(pl >> 8); aa[1] = (unsigned char)pl;
    aa[2] = (unsigned char)(id >> 8); aa[3] = (unsigned char)id;
    return w->used;
}
/* Baut HIF 0x6200 [op LE][len LE][inst][aalen BE][aa] um ein AA-Frame */
static unsigned char txf[400];
static unsigned build_tx(unsigned id, int which) {
    unsigned char *aa = txf + 7;   /* 4 HIF-Kopf + 1 inst + 2 len */
    struct wtr w = {aa, 4, sizeof txf - 7, 0};
    if (which == 1) {           /* WifiStartRequest */
        wstr(&w, 1, c_ip); wb(&w, 0x10); wvar(&w, c_port);
    } else {                    /* WifiInfoResponse */
        wstr(&w, 1, c_ssid); wstr(&w, 2, c_key); wstr(&w, 3, c_bssid);
        wb(&w, 0x20); wvar(&w, 8);     /* WPA2_PERSONAL */
        wb(&w, 0x28); wvar(&w, 0);     /* STATIC */
    }
    unsigned aalen = aa_finish(aa, &w, id);
    if (!aalen) return 0;
    unsigned pl = 1 + 2 + aalen;
    txf[0] = 0x00; txf[1] = 0x62; txf[2] = (unsigned char)pl; txf[3] = (unsigned char)(pl >> 8);
    txf[4] = (unsigned char)spp_inst;
    txf[5] = (unsigned char)(aalen >> 8); txf[6] = (unsigned char)aalen;
    return 4 + pl;
}
static void send_tx(int fd, unsigned id, int which, const char *what) {
    unsigned n = build_tx(id, which);
    if (!n) { mark("TX bauen fehlgeschlagen"); return; }
    int dummy = 0;
    int r = real(fd, WR, txf, n, &dummy);
    if (which == 2) {   /* Passwort nicht ins Log: nur Kopf zeigen */
        rec('T', txf, 4 + 3 + 4);
    } else rec('T', txf, (int)n);
    mark(r == 0 ? what : "TX devctl FEHLER");
}

/* ---------- AA-RX-Parser fuer 0x6300-Daten ---------- */
static void aa_rx(int fd, const unsigned char *d, unsigned n) {
    for (unsigned i = 0; i < n; i++) if (rx_used < sizeof rxb) rxb[rx_used++] = d[i];
    for (;;) {
        if (rx_used < 4) return;
        unsigned len = (rxb[0] << 8) | rxb[1], id = (rxb[2] << 8) | rxb[3];
        if (len > sizeof rxb - 4) { mark("AA-RX zu lang -> verworfen"); rx_used = 0; return; }
        if (rx_used < 4 + len) return;
        markn("AA <- Handy id=", id);
        if (id == 2 && !info_sent && c_ok) {
            info_sent = 1;
            send_tx(fd, 3, 2, "AA -> WifiInfoResponse gesendet (SSID/BSSID/WPA2)");
        }
        unsigned rest = rx_used - (4 + len);
        for (unsigned k = 0; k < rest; k++) rxb[k] = rxb[4 + len + k];
        rx_used = rest;
    }
}

static void reset_session(void) { spp_up = 0; start_sent = 0; info_sent = 0; rx_used = 0; }

/* ---------- WR-Pfad ---------- */
static void tweak_wr(unsigned char *d, int n) {
    if (n < 9) return;
    unsigned op = d[0] | (d[1] << 8), l = d[2] | (d[3] << 8);
    if (op == 0x030f && l == 5 && d[4] == 0 && d[5] == 0 && d[6] == 0x13 && d[8] == 0) {
        if (d[7] == 0x5a) { d[7] = 0x5b; mark("WR 030f maske 135a->135b (ungepatcht)"); }
        else mark("WR 030f maske (SPP an, PhoneServer selbst)");
        inject_armed = 1;
    }
    /* Freigabe-Antwort fuer SPP (Funktion 1) erzwingen */
    if (op == 0x0402 && l == 11 && n >= 15 && d[10] == 0 && d[11] == 0 && d[12] == 0 && d[13] == 1) {
        if (d[14] != 1) { d[14] = 1; mark("WR 0402 SPP-Freigabe: PhoneServer lehnte ab -> auf ANNEHMEN gebogen"); }
        else mark("WR 0402 SPP-Freigabe: PhoneServer nimmt an");
        auth_pending = 0;
    }
}

static int frame_op(const unsigned char *d, int n) { return (n >= 2) ? (d[0] | (d[1] << 8)) : -1; }
static int swallowable(int op) { return op == 0x6205 || op == 0x6300 || op == 0x6302 || op == 0x6200; }

/* ---------- RD-Pfad: Ereignisse auswerten (Frame bleibt fuer PhoneServer sichtbar) ---------- */
static void watch_rd(int fd, const unsigned char *p, int fl) {
    unsigned op = p[0] | (p[1] << 8), l = p[2] | (p[3] << 8);
    if (op == 0x0401 && !early_done) { early_armed = 1; mark("RD 0401 APP_INIT -> 6205 vor der Maske scharf"); }
    if (op == 0x0402 && l == 10 && fl >= 14 && p[10] == 0 && p[11] == 0 && p[12] == 0 && p[13] == 1) {
        for (int i = 0; i < 6; i++) auth_addr[i] = p[4 + i];
        auth_pending = 1; auth_wrs = 0;
        mark("RD 0402 SPP-Freigabeanfrage vom Modul (Funktion 1) !!!");
    } else if (op == 0x0407 && l == 12 && fl >= 16 && p[11] == 0 && p[12] == 0 && p[13] == 0 && p[14] == 1) {
        unsigned st = p[4];
        if (st == 0x00 || st == 0x80) {
            spp_inst = p[15]; reset_session(); spp_up = 1;
            markn("RD 0407 SPP VERBUNDEN !!! Instanz=", spp_inst);
            if (!c_ok) load_cfg();   /* WLAN-Daten erst jetzt (Skript schreibt sie zur Testzeit) */
            if (c_ok && !start_sent) {
                start_sent = 1;
                send_tx(fd, 1, 1, "AA -> WifiStartRequest gesendet (IP/Port)");
            }
        } else markn("RD 0407 SPP-Verbindung FEHLGESCHLAGEN Status=", st);
    } else if (op == 0x0409 && l == 13 && fl >= 17 && p[12] == 0 && p[13] == 0 && p[14] == 0 && p[15] == 1) {
        markn("RD 0409 SPP getrennt, Grund=", p[11]);
        reset_session();
    }
}
/* verschluckte Frames auswerten */
static void eat(int fd, const unsigned char *p, int fl) {
    unsigned op = p[0] | (p[1] << 8);
    rec('X', p, fl);
    if (op == 0x6300 && fl >= 7) {
        unsigned dl = (p[5] << 8) | p[6];
        if (7 + dl <= (unsigned)fl) aa_rx(fd, p + 7, dl);
        else mark("6300 Laenge passt nicht");
    } else if (op == 0x6200) mark("6200-CFM vom Modul (Fehler beim Senden?)");
    else if (op == 0x6302) mark("6302 Flusskontrolle vom Modul");
}

__attribute__((constructor)) static void spp7_init(void) {
    /* Kindprozesse des PhoneServers sollen den Hook NICHT erben */
    unsetenv("LD_PRELOAD");
    mark("spp9b geladen (BT-Plaetze nur bei aktiver Funk-Uebergabe; Koppeln bleibt frei)");
    load_cfg();
}

int devctl(int fd, int dcmd, void *data, size_t n, int *info) {
    if (!real) {
        static volatile int busy;
        if (busy) return 3;
        busy = 1;
        real = (devctl_t)dlsym((void *)-3, "devctl");
        if (!real) { void *h = dlopen("libc.so.3", RTLD_NOW); if (h) real = (devctl_t)dlsym(h, "devctl"); }
        busy = 0;
        if (!real) return 3;
    }
    if (dcmd == WR) {
        g_fd = fd;
        /* spp9b: Bluetooth-Plaetze erst anfassen, wenn wirklich eine Funk-Uebergabe
           konfiguriert ist (waa_wlan.cfg vorhanden). Im Leerlauf/beim Koppeln bleibt
           der Hook unsichtbar -> blockiert keine normale BT-Kopplung mehr. */
        if (!c_ok && access(WLAN_CFG, 0) == 0) load_cfg();
        if (early_armed && !early_done && c_ok) {
            early_done = 1; early_armed = 0;
            int dummy = 0;
            int re = real(fd, WR, G6205, sizeof G6205, &dummy);
            mark(re == 0 ? "INJECT 0x6205 FRUEH (vor Maske, beide Felder AA) ok" : "INJECT 0x6205 frueh fehler");
            rec('I', G6205, sizeof G6205);
        }
        if (data) { tweak_wr((unsigned char *)data, (int)n); rec('>', (const unsigned char *)data, (int)n); }
        int r = real(fd, dcmd, data, n, info);
        if (inject_armed && !injected && c_ok) {
            injected = 1;
            int dummy = 0;
            int ri = real(fd, WR, G6205, sizeof G6205, &dummy);
            mark(ri == 0 ? "INJECT 0x6205 SPAET (nach Maske, beide Felder AA) ok" : "INJECT 0x6205 spaet fehler");
            rec('I', G6205, sizeof G6205);
        }
        /* PhoneServer antwortet nicht auf SPP-Freigabe -> nach 3 WR selbst annehmen */
        if (auth_pending && ++auth_wrs >= 3) {
            auth_pending = 0;
            unsigned char a[15] = {0x02,0x04,0x0b,0x00, 0,0,0,0,0,0, 0x00,0x00,0x00,0x01, 0x01};
            for (int i = 0; i < 6; i++) a[4 + i] = auth_addr[i];
            int dummy = 0;
            int ra = real(fd, WR, a, sizeof a, &dummy);
            rec('A', a, sizeof a);
            mark(ra == 0 ? "SPP-Freigabe SELBST angenommen (PhoneServer schwieg)" : "SPP-Freigabe selbst: devctl FEHLER");
        }
        return r;
    }
    int r = real(fd, dcmd, data, n, info);
    if (dcmd == RD && r == 0 && data && n >= 4) {
        unsigned char *p = (unsigned char *)data;
        int guard = 0;
        while (swallowable(frame_op(p, (int)n)) && guard < 32) {
            int fl0 = 4 + (p[2] | (p[3] << 8)); if (fl0 > (int)n) fl0 = (int)n;
            eat(fd, p, fl0);
            int rr = real(fd, RD, data, n, info);
            if (rr != 0) { r = rr; break; }
            guard++;
        }
        if (guard >= 32 && swallowable(frame_op(p, (int)n))) mark("WARNUNG: 32 SPP-Frames am Stueck");
        int fl = 4 + (p[2] | (p[3] << 8)); if (fl > (int)n) fl = (int)n;
        if (r == 0) { rec('<', p, fl); watch_rd(fd, p, fl); }
    }
    return r;
}
