#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
karte_fertigmachen.py  –  SD-Karte fuer kabelloses Android Auto (MIB2 Delphi Discover Media) vorbereiten.

NUR fuer die eine Firmware-Version, fuer die die Bruecken gebaut sind (Pruefung unten).
Verteilt KEINE VW-Datei: der gepatchte PhoneServer wird aus der EIGENEN Original-Datei
des Nutzers erzeugt (8-Byte-Patch). Stimmt die Firmware nicht, bricht das Tool ab.

Aufruf:
  python3 karte_fertigmachen.py --karte E:\\ --phoneserver C:\\pfad\\PhoneServer_original --ssid "..." --key "..."

VORAUSSETZUNGEN: MIB2 Discover Media (Navi-Version) mit Delphi-Platine, vorher mit dem
Congo-Activator freigeschaltet (sonst fuehrt das Radio keine Karten-Skripte aus).
    --karte        Laufwerk/Ordner der SD-Karte (z.B. E:\\ oder /media/sdcard)
    --phoneserver  die ORIGINALE PhoneServer-Datei des eigenen Radios (vom Sammel-Lauf)
    --modus        dauer (Standard) | test
"""
import argparse, hashlib, os, shutil, sys

HIER = os.path.dirname(os.path.abspath(__file__))
DATEN = os.path.join(HIER, "kartendaten")

# ---- PhoneServer-Patch (nur unsere Firmware) ----
PS_SIZE      = 3412960
PS_OFFSET    = 0x196358
PS_STOCK     = bytes.fromhex("10402de930d04de2")   # muss passen -> sonst falsche Firmware
PS_PATCH     = bytes.fromhex("270400e31eff2fe1")   # ersetzt durch: return 0x427 (SPP fuer AA-Funk)
PS_STOCK_SHA = "e4d89f10d6a5597b"                  # Anfang der Original-SHA256 (Info)

def sha(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(65536), b""): h.update(b)
    return h.hexdigest()

def fehler(msg):
    print("\n  FEHLER:", msg); sys.exit(1)

def patch_phoneserver(src, dst):
    if not os.path.isfile(src): fehler("PhoneServer-Datei nicht gefunden: %s" % src)
    data = bytearray(open(src, "rb").read())
    if len(data) != PS_SIZE:
        fehler("PhoneServer hat %d Byte, erwartet %d -> andere Firmware, nicht unterstuetzt." % (len(data), PS_SIZE))
    ist = bytes(data[PS_OFFSET:PS_OFFSET+8])
    if ist == PS_PATCH:
        print("  Hinweis: PhoneServer ist bereits gepatcht.");
    elif ist != PS_STOCK:
        fehler("PhoneServer passt nicht zu unserer Firmware (Bytes an 0x%06x = %s).\n"
               "         Diese Version wird (noch) nicht unterstuetzt. Bitte Abzug melden."
               % (PS_OFFSET, ist.hex()))
    data[PS_OFFSET:PS_OFFSET+8] = PS_PATCH
    with open(dst, "wb") as f: f.write(data)
    print("  PhoneServer gepatcht -> %s (Groesse unveraendert: %d B)" % (os.path.basename(dst), len(data)))

def kopiere(src_rel, dst):
    src = os.path.join(DATEN, src_rel)
    if not os.path.isfile(src): fehler("Baustein fehlt im Tool: %s" % src_rel)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(src, dst)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--karte", required=True, help="Laufwerk/Ordner der SD-Karte")
    ap.add_argument("--phoneserver", required=True, help="eigene Original-PhoneServer-Datei")
    ap.add_argument("--ssid", required=True, help="Name des Radio-WLAN-Hotspots (steht im Radio unter WLAN)")
    ap.add_argument("--key", required=True, help="Passwort des Radio-WLAN-Hotspots")
    ap.add_argument("--modus", default="dauer", choices=["dauer", "test"])
    a = ap.parse_args()

    karte = a.karte
    if not os.path.isdir(karte): fehler("Karten-Ordner nicht gefunden: %s" % karte)
    waa = os.path.join(karte, "waa")
    rec = os.path.join(waa, "rec")
    os.makedirs(rec, exist_ok=True)

    print("== SD-Karte vorbereiten (%s-Modus) ==" % a.modus)
    print("Voraussetzung: Discover Media (Navi) mit Delphi-Platine, per Congo-Activator freigeschaltet.")
    print("Karte     :", karte)
    print("PhoneServer:", a.phoneserver)
    print()

    # 1) eigene PhoneServer-Datei patchen -> auf die Karte
    patch_phoneserver(a.phoneserver, os.path.join(waa, "PhoneServer_patched"))

    # 2) Bruecken + Konfig + Vorlagen (eigener Code)
    for f in ("waa_aa7.so", "waa_ml2.so", "waa_devctl_spp9.so", "ml_phone_def.bin",
              "AndroidAuto.dauer.launcher",
              "MirrorLinkApp.dauer.launcher", "PhoneServer.dauer.launcher"):
        kopiere(os.path.join("waa", f), os.path.join(waa, f)); print("  +", "waa/"+f)
    # WLAN-Daten des EIGENEN Radio-Hotspots (werden nirgends hochgeladen, nur auf die Karte geschrieben)
    with open(os.path.join(waa, "wlan_base.cfg"), "w", newline="\n") as f:
        f.write("port=5288\nssid=%s\nkey=%s\n" % (a.ssid, a.key))
    print("  + waa/wlan_base.cfg (eigene Hotspot-Daten)")
    for f in ("ev_4df.bin",):
        kopiere(os.path.join("waa", "rec", f), os.path.join(rec, f)); print("  +", "waa/rec/"+f)

    # 3) Steuer-Skript (Installer) + Not-Aus
    kopiere(os.path.join("root", "delphi.sh"), os.path.join(karte, "delphi.sh")); print("  + delphi.sh")
    kopiere(os.path.join("root", "delphi_notaus.sh"), os.path.join(karte, "delphi_notaus.sh")); print("  + delphi_notaus.sh")

    # 4) Pruefsummen schreiben
    sums = os.path.join(karte, "SHA256SUMS.txt")
    with open(sums, "w") as s:
        for root, _, files in os.walk(karte):
            for fn in sorted(files):
                if fn == "SHA256SUMS.txt": continue
                p = os.path.join(root, fn)
                s.write("%s  %s\n" % (sha(p), os.path.relpath(p, karte).replace("\\", "/")))
    print("  + SHA256SUMS.txt")
    print("\nFERTIG. Karte ins Radio, Zuendung an, ~2 min, Radio neu starten.")
    print("Danach kommt kabelloses Android Auto automatisch. Not-Aus: delphi_notaus.sh -> delphi.sh umbenennen.")

if __name__ == "__main__":
    main()
