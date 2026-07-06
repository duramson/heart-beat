#!/usr/bin/env python3
# DER funktionierende macOS-Flash (2026-07-02, ersetzt den Legacy-Mount-Trick):
# fskits msdos-Treiber bricht nur bei xattr-Kopien (cp, Finder, ditto) --
# plain O_WRONLY-Writes mit fsync gehen durch. Kein sudo, kein Remount.
#
#   python3 flash-macos-uf2write.py <pfad/zur.uf2>
#
# Board vorher per RST-Doppeltipp in den Bootloader (XIAO-SENSE mountet).
# Erfolg = Volume verschwindet nach dem Write (Bootloader flasht + rebootet).
import os, sys, time

src = sys.argv[1] if len(sys.argv) > 1 else None
if not src or not os.path.isfile(src):
    sys.exit(f"Aufruf: {sys.argv[0]} <pfad/zur.uf2>")
vol = '/Volumes/XIAO-SENSE'
if not os.path.isdir(vol):
    sys.exit(">>> XIAO-SENSE nicht gemountet -> RST doppelt tippen.")

data = open(src, 'rb').read()
print(f"Schreibe {len(data)} Bytes ({len(data)//512} UF2-Bloecke) ...")
written = 0
try:
    fd = os.open(os.path.join(vol, 'FW.UF2'), os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o644)
    for off in range(0, len(data), 4096):
        chunk = data[off:off+4096]
        os.write(fd, chunk)
        written += len(chunk)
        if off % 32768 == 0:
            os.fsync(fd)
            time.sleep(0.01)
    os.fsync(fd)
    os.close(fd)
except OSError as e:
    # Abriss NACH dem letzten Byte = Board rebootet mitten im close -> OK
    if written < len(data):
        sys.exit(f">>> OSError nach {written}/{len(data)} Bytes: {e}")
    print(f"(OSError beim Abschluss -- alle Daten waren raus: {e})")

for i in range(20):
    if not os.path.isdir(vol):
        print(f">>> Volume nach {i}s WEG -> geflasht, Board rebootet.")
        sys.exit(0)
    time.sleep(1)
print(">>> Volume nach 20s noch da -- Bootloader hat nicht uebernommen.")
sys.exit(1)
