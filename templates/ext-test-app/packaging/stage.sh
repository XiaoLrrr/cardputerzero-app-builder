#!/usr/bin/env bash
set -euo pipefail

install -m 755 cp0-ext-test "${STAGE}${APP_INSTALL_DIR}/cp0-ext-test"

cat > "${STAGE}${INSTALL_PREFIX}/bin/run-cp0-ext-test" <<EOF
#!/bin/sh
set -eu
if [ -z "\${LV_LINUX_FBDEV_DEVICE:-}" ]; then
    if [ -e /dev/fb_lcd ]; then
        export LV_LINUX_FBDEV_DEVICE="/dev/fb_lcd"
        export FBDEV="/dev/fb_lcd"
    elif [ -r /proc/fb ]; then
        FB_NODE="\$(awk '/panel-mipi|fb_st7789v/ {print "/dev/fb" \$1; exit}' /proc/fb)"
        if [ -n "\${FB_NODE}" ] && [ -e "\${FB_NODE}" ]; then
            export LV_LINUX_FBDEV_DEVICE="\${FB_NODE}"
            export FBDEV="\${FB_NODE}"
        fi
    fi
fi
exec "${APP_INSTALL_DIR}/cp0-ext-test" "\$@"
EOF
chmod 755 "${STAGE}${INSTALL_PREFIX}/bin/run-cp0-ext-test"

# Generate clean 128x128 PNG icon (stdlib only, no Pillow needed)
python3 - "${STAGE}${INSTALL_PREFIX}/share/images/cp0-ext-test.png" <<'PY'
import struct, sys, zlib

W, H = 128, 128
rows = []
for y in range(H):
    row = bytearray([0])
    for x in range(W):
        # Dark slate background with cyan PCB/chip traces and green status LED
        if 8 <= x < 120 and 8 <= y < 120 and (x < 14 or x >= 114 or y < 14 or y >= 114):
            r, g, b = 56, 189, 248
        elif 92 <= x < 106 and 22 <= y < 36:
            r, g, b = 74, 222, 128
        elif 34 <= x < 94 and 34 <= y < 94 and (x < 40 or x >= 88 or y < 40 or y >= 88):
            r, g, b = 56, 189, 248
        elif 44 <= x < 84 and 44 <= y < 84:
            r, g, b = 28, 44, 68
        elif (x in (24, 25, 102, 103) and 42 <= y < 86 and ((y - 42) % 12 < 5)) or \
             (y in (24, 25, 102, 103) and 42 <= x < 86 and ((x - 42) % 12 < 5)):
            r, g, b = 250, 204, 21
        else:
            r, g, b = 14, 20, 32
        row.extend((r, g, b, 255))
    rows.append(bytes(row))

def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

png = (
    b"\x89PNG\r\n\x1a\n"
    + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0))
    + chunk(b"IDAT", zlib.compress(b"".join(rows), 9))
    + chunk(b"IEND", b"")
)
with open(sys.argv[1], "wb") as f:
    f.write(png)
PY
