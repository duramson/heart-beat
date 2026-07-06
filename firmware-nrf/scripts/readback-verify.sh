#!/bin/bash
# Readback-Verify: Flash-Inhalt vom UF2-Bootloader zuruecklesen und gegen das
# geflashte Image vergleichen -- testet die "Bootloader korrumpiert grosse
# Images"-These OHNE SWD-Probe.
#
# Ablauf: Board per RST-Doppeltipp in den Bootloader (XIAO-SENSE mountet),
# dann:  bash readback-verify.sh <pfad/zum/geflashten.uf2>
#
# CURRENT.UF2 auf dem Laufwerk ist der live vom Bootloader generierte
# Flash-Inhalt. Wir vergleichen alle Adressbereiche, die das geflashte
# Image abdeckt, Byte fuer Byte.
set -e
UF2="${1:?Aufruf: readback-verify.sh <geflashtes.uf2>}"
VOL="/Volumes/XIAO-SENSE"
[ -d "$VOL" ] || { echo ">>> XIAO-SENSE nicht gemountet -> RST doppelt tippen."; exit 1; }

OUT="${TMPDIR:-/tmp}/xiao-readback"
mkdir -p "$OUT"
echo "=== Bootloader-Info ==="
cat "$VOL/INFO_UF2.TXT" 2>/dev/null || echo "(INFO_UF2.TXT nicht lesbar)"

echo "=== CURRENT.UF2 lesen (kann etwas dauern) ==="
# Lesen geht auch unterm fskit-Mount (der Bug betrifft Schreiben/xattr).
cp "$VOL/CURRENT.UF2" "$OUT/CURRENT.UF2"
ls -la "$OUT/CURRENT.UF2"

python3 - "$UF2" "$OUT/CURRENT.UF2" <<'EOF'
import struct, sys

def blocks(path):
    d = open(path, 'rb').read()
    out = {}
    for i in range(len(d) // 512):
        b = d[i*512:(i+1)*512]
        m0, m1, flags, addr, sz, seq, tot, fam = struct.unpack('<8I', b[:32])
        if m0 != 0x0A324655:
            continue
        out[addr] = b[32:32+sz]
    return out

written = blocks(sys.argv[1])
device  = blocks(sys.argv[2])

# Geraete-Bloecke zu einem Adressraum zusammensetzen (Blockgroessen koennen abweichen)
dev_mem = {}
for addr, payload in device.items():
    for off in range(len(payload)):
        dev_mem[addr + off] = payload[off]

bad = 0
missing = 0
first_bad = None
total = 0
for addr, payload in sorted(written.items()):
    for off, byte in enumerate(payload):
        a = addr + off
        total += 1
        if a not in dev_mem:
            missing += 1
            continue
        if dev_mem[a] != byte:
            bad += 1
            if first_bad is None:
                first_bad = (a, byte, dev_mem[a])

print(f"=== Vergleich: {total} Bytes im geschriebenen Image ===")
if missing:
    print(f">>> {missing} Bytes vom Readback NICHT abgedeckt (CURRENT.UF2 endet frueher?)")
if bad:
    a, w, r = first_bad
    print(f">>> KORRUPT: {bad} Bytes weichen ab! Erste Abweichung @ {a:#x}: geschrieben {w:#04x}, gelesen {r:#04x}")
    print(">>> Flash-Korruptions-These BESTAETIGT -> Bootloader/MSC-Pfad ist das Problem.")
    sys.exit(2)
if not missing:
    print(">>> Flash-Inhalt IDENTISCH mit geschriebenem Image.")
    print(">>> Flash-Korruptions-These WIDERLEGT -> App liegt korrekt im Flash, Fehler ist Laufzeit.")
EOF
