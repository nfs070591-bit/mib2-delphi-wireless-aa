#!/bin/sh
# waa DAUERBETRIEB einrichten - EIGENSTAENDIG fuer ein frisches Radio.
# Kabelloses Android Auto bei jedem Start: PhoneServer (BT-Uebergabe) + AndroidAuto (Bruecke) + MirrorLinkApp (WLAN-Geraet).
# Sichert die Originale SELBST, bevor etwas ersetzt wird. Schutz: Absturzzaehler je Programm
# (3 Starts ohne 120 s Stabilitaet -> Original), Not-Aus per Karte (delphi_notaus.sh) oder Datei $W/aus.
cd / && mount -uw /sdc1/
[ -f /dev/shmem/waa_dauer ] && exit 0
echo 1 > /dev/shmem/waa_dauer
mount -uw /extbin
W=/extbin/apps/waa; BIN=/extbin/apps/bin; C=/sdc1/waa; L=/sdc1/waa_dauer.log
mkdir -p $W 2>/dev/null
echo "==== dauer-frisch $(date)" >> $L
ende(){ mv /sdc1/delphi.sh /sdc1/delphi_dauer_gelaufen.txt; echo "ende $(date)" >> $L; sync; }
gr(){ set -- $(ls -l "$1" 2>/dev/null); echo "$5"; }
pruef(){ [ "$(gr $1)" = "$2" ] || { echo "FEHLER $1 Groesse $(gr $1) statt $2 - nichts geaendert" >> $L; ende; exit 1; }; }

# 1. Karte vollstaendig?
pruef $C/waa_aa7.so 25928
pruef $C/waa_ml2.so 13824
pruef $C/waa_devctl_spp9.so 12920
pruef $C/PhoneServer_patched 3412960
pruef $C/ml_phone_def.bin 364
pruef $C/AndroidAuto.dauer.launcher 676
pruef $C/MirrorLinkApp.dauer.launcher 684
pruef $C/PhoneServer.dauer.launcher 715
[ -f $C/wlan_base.cfg ] || { echo "FEHLER wlan_base.cfg fehlt" >> $L; ende; exit 1; }

# 2. Originale SELBST sichern (nur wenn im bin noch das echte Original liegt). Idempotent.
#    AndroidAuto
if [ ! -f $W/AndroidAuto.orig ]; then
  [ "$(gr $BIN/AndroidAuto)" = "442855" ] || { echo "FEHLER AndroidAuto im bin ist nicht Original ($(gr $BIN/AndroidAuto)) - Abbruch, nichts geaendert" >> $L; ende; exit 1; }
  cp $BIN/AndroidAuto $W/AndroidAuto.orig
fi
pruef $W/AndroidAuto.orig 442855
#    MirrorLinkApp
if [ ! -f $W/MirrorLinkApp.orig ]; then
  [ "$(gr $BIN/MirrorLinkApp)" = "652947" ] || { echo "FEHLER MirrorLinkApp im bin ist nicht Original ($(gr $BIN/MirrorLinkApp)) - Abbruch" >> $L; ende; exit 1; }
  cp $BIN/MirrorLinkApp $W/MirrorLinkApp.orig
fi
pruef $W/MirrorLinkApp.orig 652947
#    PhoneServer (Stock-Sicherung). Auf frischem Radio ist $BIN/PhoneServer das Original.
if [ ! -f $W/PhoneServer ]; then
  [ "$(gr $BIN/PhoneServer)" = "3412960" ] || { echo "FEHLER PhoneServer im bin unerwartet ($(gr $BIN/PhoneServer)) - Abbruch" >> $L; ende; exit 1; }
  cp $BIN/PhoneServer $W/PhoneServer
fi
pruef $W/PhoneServer 3412960
#    .real-Kopien fuers Fallback
[ "$(gr $BIN/AndroidAuto.real)" = "442855" ] || cp $W/AndroidAuto.orig $BIN/AndroidAuto.real
[ "$(gr $BIN/MirrorLinkApp.real)" = "652947" ] || cp $W/MirrorLinkApp.orig $BIN/MirrorLinkApp.real
pruef $BIN/AndroidAuto.real 442855
pruef $BIN/MirrorLinkApp.real 652947

# 3. Kabel-Aufzeichnung (Vorlage) vorhanden?
for r in ev_4df.bin; do [ -f $W/$r ] || cp $C/rec/$r $W/$r 2>>$L; done
[ "$(gr $W/ev_4df.bin)" = "504" ] || { echo "FEHLER ev_4df.bin fehlt/falsch" >> $L; ende; exit 1; }

# 4. Bausteine kopieren (geprueft)
cp $C/waa_aa7.so $W/waa_aa.so; pruef $W/waa_aa.so 25928
cp $C/waa_ml2.so $W/waa_ml.so; pruef $W/waa_ml.so 13824
cp $C/waa_devctl_spp9.so $W/waa_devctl.so; pruef $W/waa_devctl.so 12920
cp $C/PhoneServer_patched $W/PhoneServer_patched; pruef $W/PhoneServer_patched 3412960
cp $C/ml_phone_def.bin $W/ml_phone_def.bin

# 5. WLAN-Daten fuer die BT-Uebergabe (Hotspot-MAC, fest 192.168.1.1)
n=0; B=""
while [ $n -lt 24 ]; do
  B=$(SOCK=/dev/d_ugzzf ifconfig wlan0 2>/dev/null | /proc/boot/awk '/address:/{print $2; exit}')
  [ -n "$B" ] && [ "$B" != "00:00:00:00:00:00" ] && break
  sleep 5; n=$((n+1))
done
if [ -n "$B" ] && [ "$B" != "00:00:00:00:00:00" ]; then
  cp $C/wlan_base.cfg $W/waa_wlan.cfg; echo "ip=192.168.1.1" >> $W/waa_wlan.cfg; echo "bssid=$B" >> $W/waa_wlan.cfg
  echo "WLAN-Konfig geschrieben (MAC gefunden nach $n x 5 s)" >> $L
else
  [ -f $W/waa_wlan.cfg ] && echo "MAC nicht gefunden - alte WLAN-Konfig bleibt" >> $L || { cp $C/wlan_base.cfg $W/waa_wlan.cfg; echo "ip=192.168.1.1" >> $W/waa_wlan.cfg; echo "MAC nicht gefunden - WLAN-Konfig ohne bssid (Handy verbindet per SSID)" >> $L; }
fi

# 6. Launcher setzen, Schalter ZULETZT an
cp $C/AndroidAuto.dauer.launcher $BIN/AndroidAuto.neu && mv $BIN/AndroidAuto.neu $BIN/AndroidAuto
cp $C/MirrorLinkApp.dauer.launcher $BIN/MirrorLinkApp.neu && mv $BIN/MirrorLinkApp.neu $BIN/MirrorLinkApp
cp $C/PhoneServer.dauer.launcher $BIN/PhoneServer.neu && mv $BIN/PhoneServer.neu $BIN/PhoneServer
chmod 755 $BIN/AndroidAuto $BIN/MirrorLinkApp $BIN/PhoneServer $BIN/AndroidAuto.real $BIN/MirrorLinkApp.real
rm -f $W/aus $W/permit $W/permit_aa $W/permit_ml $W/permit_mh $W/start_aa $W/start_ml $W/start_ps $W/ml_aus $W/mh_aus
echo > $W/dauer
ls -l $BIN/AndroidAuto $BIN/MirrorLinkApp $BIN/PhoneServer $W >> $L 2>&1
echo "DAUERBETRIEB AN - Radio neu starten (Zuendung aus, Tuer auf/zu, warten)" >> $L
ende; exit 0
