#!/bin/bash
# Raw-UF2-Flash, umgeht den kaputten fskit-FAT-Mount.
# Verifiziert das Ziel-Device strikt, bevor irgendwas geschrieben wird.
# Aufruf:  sudo bash flash-macos-dd.sh <pfad/zur.uf2>
set -e

UF2="${1:?Aufruf: flash-macos-dd.sh <pfad/zur.uf2>}"
[ -f "$UF2" ] || { echo "FEHLER: UF2 nicht gefunden: $UF2"; exit 1; }

# Device anhand des Volume-Namens bestimmen (nicht hartkodiert)
DEV=$(diskutil info "XIAO-SENSE" 2>/dev/null | awk -F': *' '/Device Node/{print $2}')
[ -n "$DEV" ] || { echo "FEHLER: 'XIAO-SENSE' nicht gemountet -> RST doppelt tippen."; exit 1; }

# Sicherheits-Gates: Media-Name muss 'nRF UF2' sein UND Groesse < 50 MB
MEDIA=$(diskutil info "$DEV" | awk -F': *' '/Device \/ Media Name/{print $2}')
BYTES=$(diskutil info "$DEV" | awk -F'[()]' '/Disk Size/{print $2}' | awk '{print $1}')
echo ">>> Ziel: $DEV  Media='$MEDIA'  Bytes=$BYTES"
case "$MEDIA" in *"nRF UF2"*) ;; *) echo "ABBRUCH: Media-Name ist nicht 'nRF UF2'."; exit 1;; esac
if [ -z "$BYTES" ] || [ "$BYTES" -gt 52428800 ]; then echo "ABBRUCH: Device zu gross (kein Bootloader-Drive)."; exit 1; fi

echo ">>> Sicher: das IST der XIAO-Bootloader. Schreibe $UF2 ..."
diskutil unmountDisk "$DEV"
dd if="$UF2" of="$DEV" bs=512
echo ">>> Fertig. Bootloader sollte jetzt flashen + in die App rebooten."
