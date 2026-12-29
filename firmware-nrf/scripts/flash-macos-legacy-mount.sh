#!/bin/bash
# Quick-Try: fskit umgehen via altem /sbin/mount_msdos -> natives cp.
# Aufruf:  sudo bash flash-macos-legacy-mount.sh <pfad/zur.uf2>
UF2="${1:?Aufruf: flash-macos-legacy-mount.sh <pfad/zur.uf2>}"
[ -f "$UF2" ] || { echo "UF2 fehlt: $UF2"; exit 1; }

echo "=== /sbin/mount_msdos vorhanden? ==="
ls -la /sbin/mount_msdos 2>&1 || { echo ">>> KEIN mount_msdos -> Legacy-Treiber entfernt. Route tot, dann SWD."; exit 1; }

DEV=$(diskutil info "XIAO-SENSE" 2>/dev/null | awk -F': *' '/Device Node/{print $2}')
[ -n "$DEV" ] || { echo ">>> XIAO-SENSE nicht gemountet -> RST doppelt tippen."; exit 1; }
echo ">>> Device: $DEV"

echo "=== fskit-Mount aushaengen (Device bleibt) ==="
diskutil unmount "$DEV" 2>&1 || diskutil unmountDisk "$DEV" 2>&1

MNT=/tmp/xiaomnt
mkdir -p "$MNT"
echo "=== Legacy mount_msdos $DEV -> $MNT ==="
if ! /sbin/mount_msdos "$DEV" "$MNT" 2>&1; then
  echo ">>> mount_msdos FEHLER -> Legacy-Treiber funktioniert nicht (vermutlich fskit-only auf macOS 26). Dann SWD."
  exit 1
fi
echo "Mount-Flags jetzt (steht hier 'fskit', hat's NICHT geholfen):"
mount | grep -i "$MNT"

echo "=== nativer Copy: cp -X (ohne xattr) ==="
if cp -X "$UF2" "$MNT"/FW.UF2; then
  WB=$(ls -la "$MNT"/FW.UF2 | awk '{print $5}')
  echo ">>> COPY OK -- $WB bytes geschrieben (Soll: $(ls -la "$UF2" | awk '{print $5}'))"
  sync
else
  echo ">>> COPY FEHLER rc=$? -> auch Legacy-Mount schreibt nicht. SWD."
  exit 1
fi

echo ">>> Warte, ob Bootloader flasht + Drive verschwindet..."
for i in $(seq 1 20); do
  mount | grep -q "$MNT" || { echo "[$i s] Drive WEG -> GEFLASHT, Board rebootet!"; exit 0; }
  sleep 1
done
echo "Drive noch da nach 20s -- Copy lag, aber Bootloader hat (noch) nicht uebernommen."
