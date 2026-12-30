#!/bin/sh
# waa NOT-AUS / Rueckbau: alle Originale zurueck (PhoneServer, AndroidAuto, MirrorLinkApp, MediaHandler),
# Dauerbetrieb aus. Gesicherte Dateien und Aufzeichnungen bleiben in /extbin/apps/waa.
cd / && mount -uw /sdc1/
mount -uw /extbin
W=/extbin/apps/waa; BIN=/extbin/apps/bin; L=/sdc1/waa_notaus.log
echo "==== notaus $(date)" >> $L
echo > $W/aus; rm -f $W/dauer $W/permit $W/permit_aa $W/permit_ml $W/permit_mh; sync
gr(){ set -- $(ls -l "$1" 2>/dev/null); echo "$5"; }
zurueck(){ # name sicherung groesse
  if [ "$(gr $2)" = "$3" ]; then
    if [ "$(gr $BIN/$1)" != "$3" ]; then cp $2 $BIN/$1.neu && mv $BIN/$1.neu $BIN/$1 && chmod 755 $BIN/$1; echo "$1 Original zurueck" >> $L; else echo "$1 war schon original" >> $L; fi
  else echo "$1: keine passende Sicherung ($(gr $2)) - Launcher bleibt, startet aber wegen 'aus' das Original" >> $L; fi
}
zurueck PhoneServer $W/PhoneServer 3412960
zurueck AndroidAuto $W/AndroidAuto.orig 442855
zurueck MirrorLinkApp $W/MirrorLinkApp.orig 652947
[ -f $W/MediaHandler.orig ] && zurueck MediaHandler $W/MediaHandler.orig 428575
ls -l $BIN/PhoneServer $BIN/AndroidAuto $BIN/MirrorLinkApp $BIN/MediaHandler >> $L 2>&1
mkdir -p /sdc1/waa_logs; cp $W/*.log /sdc1/waa_logs/ 2>/dev/null
mv /sdc1/delphi.sh /sdc1/delphi_notaus_gelaufen.txt; echo "fertig $(date) - Radio neu starten" >> $L; sync
