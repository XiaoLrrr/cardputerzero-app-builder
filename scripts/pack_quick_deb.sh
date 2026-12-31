#!/usr/bin/env bash
# Zero-boilerplate APPLaunch .deb packager for CardputerZero.
# Wraps an AArch64 ELF binary or a Python entrypoint into an APPLaunch-compatible
# Debian package without requiring hand-written packaging scripts.
set -euo pipefail
export LC_ALL=C

usage() {
    cat <<'EOF'
Usage:
  pack_quick_deb.sh \
    --pkg-name <debian-pkg-name> \
    --app-name <display-name> \
    --version <semver> \
    (--binary <aarch64-elf> | --python-entry <script.py>) \
    [--project-dir <dir>] \
    [--output-dir <dir>] \
    [--description <text>] \
    [--depends <csv>] \
    [--icon <path.png>] \
    [--terminal <true|false>] \
    [--sudo-launch <0|1>] \
    [--maintainer <name <email>>]
EOF
}

PKG_NAME=""
APP_NAME=""
VERSION="0.1.0"
REVISION="cp0test1"
BINARY_PATH=""
PYTHON_ENTRY=""
PROJECT_DIR=""
OUTPUT_DIR=""
DESCRIPTION="CardputerZero application packaged by cardputerzero-app-builder"
DEPENDS=""
ICON_PATH=""
TERMINAL="false"
SUDO_LAUNCH="0"
MAINTAINER="CardputerZero Developer <dev@cardputer.local>"
HOMEPAGE="https://github.com/XiaoLrrr/cardputerzero-app-builder"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --pkg-name)     PKG_NAME="$2"; shift 2 ;;
        --app-name)     APP_NAME="$2"; shift 2 ;;
        --version)      VERSION="$2"; shift 2 ;;
        --revision)     REVISION="$2"; shift 2 ;;
        --binary)       BINARY_PATH="$2"; shift 2 ;;
        --python-entry) PYTHON_ENTRY="$2"; shift 2 ;;
        --project-dir)  PROJECT_DIR="$2"; shift 2 ;;
        --output-dir)   OUTPUT_DIR="$2"; shift 2 ;;
        --description)  DESCRIPTION="$2"; shift 2 ;;
        --depends)      DEPENDS="$2"; shift 2 ;;
        --icon)         ICON_PATH="$2"; shift 2 ;;
        --terminal)     TERMINAL="$2"; shift 2 ;;
        --sudo-launch)  SUDO_LAUNCH="$2"; shift 2 ;;
        --maintainer)   MAINTAINER="$2"; shift 2 ;;
        --homepage)     HOMEPAGE="$2"; shift 2 ;;
        -h|--help)      usage; exit 0 ;;
        *)
            echo "ERROR: Unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
    esac
done

[[ -n "${PKG_NAME}" ]] || { echo "ERROR: --pkg-name is required" >&2; exit 2; }
if [[ -z "${BINARY_PATH}" && -z "${PYTHON_ENTRY}" ]]; then
    echo "ERROR: Either --binary or --python-entry must be provided" >&2
    exit 2
fi

# Sanitize package name to valid Debian policy (lowercase, digits, . + -).
PKG_NAME="$(printf '%s' "${PKG_NAME}" | tr '[:upper:]' '[:lower:]' | sed -E 's/[^a-z0-9.+-]+/-/g; s/^[^a-z0-9]+//; s/-+$//')"
[[ -n "${PKG_NAME}" ]] || PKG_NAME="cp0-app"
APP_NAME="${APP_NAME:-${PKG_NAME}}"

if [[ -n "${BINARY_PATH}" ]]; then
    [[ -f "${BINARY_PATH}" ]] || { echo "ERROR: Binary not found: ${BINARY_PATH}" >&2; exit 1; }
    BINARY_PATH="$(cd "$(dirname "${BINARY_PATH}")" && pwd)/$(basename "${BINARY_PATH}")"
    ARCH="arm64"
    if command -v readelf >/dev/null 2>&1; then
        if ! readelf -h "${BINARY_PATH}" 2>/dev/null | grep -qi 'AArch64'; then
            echo "ERROR: Binary is not AArch64 ELF: ${BINARY_PATH}" >&2
            file "${BINARY_PATH}" >&2 || true
            exit 1
        fi
    fi
else
    [[ -f "${PYTHON_ENTRY}" ]] || { echo "ERROR: Python entry not found: ${PYTHON_ENTRY}" >&2; exit 1; }
    PYTHON_ENTRY="$(cd "$(dirname "${PYTHON_ENTRY}")" && pwd)/$(basename "${PYTHON_ENTRY}")"
    ARCH="all"
fi

if [[ -n "${PROJECT_DIR}" ]]; then
    PROJECT_DIR="$(cd "${PROJECT_DIR}" && pwd)"
fi
OUTPUT_DIR="${OUTPUT_DIR:-${PWD}/dist}"
mkdir -p "${OUTPUT_DIR}"

INSTALL_PREFIX="/usr/share/APPLaunch"
APP_INSTALL_DIR="${INSTALL_PREFIX}/apps/${PKG_NAME}"
STAGE="$(mktemp -d -t cp0-quick-deb-XXXXXXXX)"
trap 'rm -rf "${STAGE}"' EXIT
chmod 755 "${STAGE}"

mkdir -p \
    "${STAGE}/DEBIAN" \
    "${STAGE}${INSTALL_PREFIX}/applications" \
    "${STAGE}${INSTALL_PREFIX}/bin" \
    "${STAGE}${INSTALL_PREFIX}/share/images" \
    "${STAGE}${APP_INSTALL_DIR}"

# Generate a clean 128x128 PNG icon with stdlib zlib if none provided.
generate_placeholder_icon() {
    local dst="$1"
    local label="$2"
    python3 - "${dst}" "${label}" <<'PY'
import hashlib, struct, sys, zlib

dst, label = sys.argv[1], sys.argv[2]
W, H = 128, 128
h = hashlib.sha256(label.encode("utf-8")).digest()
# Pleasant dark-tech palette derived deterministically from app name
bg_r, bg_g, bg_b = 18 + (h[0] % 24), 24 + (h[1] % 28), 38 + (h[2] % 40)
ac_r, ac_g, ac_b = 70 + (h[3] % 160), 140 + (h[4] % 100), 170 + (h[5] % 80)

rows = []
for y in range(H):
    row = bytearray([0])  # filter type 0
    for x in range(W):
        # Border frame
        if 8 <= x < W - 8 and 8 <= y < H - 8 and (x < 14 or x >= W - 14 or y < 14 or y >= H - 14):
            r, g, b, a = ac_r, ac_g, ac_b, 255
        # Subtle inner chip / grid motif
        elif 34 <= x < W - 34 and 34 <= y < H - 34 and ((x - 34) % 15 < 3 or (y - 34) % 15 < 3):
            r, g, b, a = ac_r, ac_g, ac_b, 255
        elif 44 <= x < W - 44 and 44 <= y < H - 44:
            r, g, b, a = min(255, bg_r + 22), min(255, bg_g + 26), min(255, bg_b + 34), 255
        else:
            r, g, b, a = bg_r, bg_g, bg_b, 255
        row.extend((r, g, b, a))
    rows.append(bytes(row))

raw = b"".join(rows)

def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

ihdr = struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0)
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
with open(dst, "wb") as f:
    f.write(png)
PY
}

ICON_DST="${STAGE}${INSTALL_PREFIX}/share/images/${PKG_NAME}.png"
if [[ -n "${ICON_PATH}" && -f "${ICON_PATH}" ]]; then
    cp -f "${ICON_PATH}" "${ICON_DST}"
elif [[ -n "${PROJECT_DIR}" ]]; then
    # Auto-pick a plausible PNG icon if the project ships one.
    found_icon=""
    for cand in \
        "${PROJECT_DIR}/icon.png" \
        "${PROJECT_DIR}/packaging/icon.png" \
        "${PROJECT_DIR}/assets/icon.png" \
        "${PROJECT_DIR}/assets/images/${PKG_NAME}.png" \
        "${PROJECT_DIR}/assets/images/icon.png"; do
        if [[ -f "${cand}" ]]; then
            found_icon="${cand}"
            break
        fi
    done
    if [[ -n "${found_icon}" ]]; then
        cp -f "${found_icon}" "${ICON_DST}"
    else
        generate_placeholder_icon "${ICON_DST}" "${PKG_NAME}"
    fi
else
    generate_placeholder_icon "${ICON_DST}" "${PKG_NAME}"
fi

WRAPPER_REL="bin/run-${PKG_NAME}"
WRAPPER_DST="${STAGE}${INSTALL_PREFIX}/${WRAPPER_REL}"

if [[ -n "${BINARY_PATH}" ]]; then
    BIN_NAME="$(basename "${BINARY_PATH}")"
    install -m 755 "${BINARY_PATH}" "${STAGE}${APP_INSTALL_DIR}/${BIN_NAME}"

    # Copy common runtime asset directories if present next to the project.
    if [[ -n "${PROJECT_DIR}" ]]; then
        for asset_dir in assets resources data fonts images config; do
            if [[ -d "${PROJECT_DIR}/${asset_dir}" ]]; then
                cp -a "${PROJECT_DIR}/${asset_dir}" "${STAGE}${APP_INSTALL_DIR}/"
            fi
        done
    fi

    cat > "${WRAPPER_DST}" <<EOF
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
cd "${APP_INSTALL_DIR}"
exec "${APP_INSTALL_DIR}/${BIN_NAME}" "\$@"
EOF
    chmod 755 "${WRAPPER_DST}"
    DEFAULT_DEPENDS="libc6"
else
    ENTRY_REL="$(basename "${PYTHON_ENTRY}")"
    if [[ -n "${PROJECT_DIR}" ]]; then
        # Copy project Python files & assets while skipping build/git clutter.
        python3 - "${PROJECT_DIR}" "${STAGE}${APP_INSTALL_DIR}" <<'PY'
import os, shutil, sys
src, dst = sys.argv[1], sys.argv[2]
skip = {".git", ".cache", "build", "dist", "work", "out", "__pycache__", ".venv", "venv", "dependencies"}
for entry in os.listdir(src):
    if entry in skip:
        continue
    s = os.path.join(src, entry)
    d = os.path.join(dst, entry)
    if os.path.isdir(s):
        shutil.copytree(s, d, ignore=shutil.ignore_patterns("__pycache__", "*.pyc", ".git"), dirs_exist_ok=True)
    elif os.path.isfile(s):
        shutil.copy2(s, d)
PY
        ENTRY_REL="$(python3 -c 'import os,sys; print(os.path.relpath(sys.argv[1], sys.argv[2]))' "${PYTHON_ENTRY}" "${PROJECT_DIR}")"
    else
        install -m 755 "${PYTHON_ENTRY}" "${STAGE}${APP_INSTALL_DIR}/${ENTRY_REL}"
    fi

    cat > "${WRAPPER_DST}" <<EOF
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
cd "${APP_INSTALL_DIR}"
exec python3 "${APP_INSTALL_DIR}/${ENTRY_REL}" "\$@"
EOF
    chmod 755 "${WRAPPER_DST}"
    DEFAULT_DEPENDS="python3"
fi

DESKTOP_EXEC="${WRAPPER_REL}"
if [[ "${SUDO_LAUNCH}" == "1" ]]; then
    mkdir -p "${STAGE}/etc/sudoers.d"
    cat > "${STAGE}/etc/sudoers.d/${PKG_NAME}" <<EOF
# Internal hardware bring-up rule (NOT permitted for public Store uploads).
%gpio ALL=(root) NOPASSWD: ${INSTALL_PREFIX}/${WRAPPER_REL}
%sudo ALL=(root) NOPASSWD: ${INSTALL_PREFIX}/${WRAPPER_REL}
EOF
    chmod 440 "${STAGE}/etc/sudoers.d/${PKG_NAME}"

    SUDO_WRAPPER_REL="bin/run-${PKG_NAME}-sudo"
    cat > "${STAGE}${INSTALL_PREFIX}/${SUDO_WRAPPER_REL}" <<EOF
#!/bin/sh
exec sudo -n "${INSTALL_PREFIX}/${WRAPPER_REL}"
EOF
    chmod 755 "${STAGE}${INSTALL_PREFIX}/${SUDO_WRAPPER_REL}"
    DESKTOP_EXEC="${SUDO_WRAPPER_REL}"
    DEFAULT_DEPENDS="${DEFAULT_DEPENDS}, sudo"
fi

cat > "${STAGE}${INSTALL_PREFIX}/applications/${PKG_NAME}.desktop" <<EOF
[Desktop Entry]
Name=${APP_NAME}
Exec=${DESKTOP_EXEC}
Terminal=${TERMINAL}
Sysplause=true
Icon=share/images/${PKG_NAME}.png
Type=Application
EOF

FINAL_DEPENDS="${DEPENDS:-${DEFAULT_DEPENDS}}"
INSTALLED_SIZE="$(du -sk "${STAGE}/usr" 2>/dev/null | awk '{print $1}' || echo 0)"
PACKAGED_DATE="$(date -u '+%Y-%m-%d %H:%M:%S')"

{
    echo "Package: ${PKG_NAME}"
    echo "Version: ${VERSION}-${REVISION}"
    echo "Section: APPLaunch"
    echo "Priority: optional"
    echo "Architecture: ${ARCH}"
    echo "Maintainer: ${MAINTAINER}"
    echo "Homepage: ${HOMEPAGE}"
    echo "Installed-Size: ${INSTALLED_SIZE}"
    echo "Packaged-Date: ${PACKAGED_DATE}"
    if [[ -n "${FINAL_DEPENDS}" ]]; then
        echo "Depends: ${FINAL_DEPENDS}"
    fi
    echo "Description: ${DESCRIPTION}"
} > "${STAGE}/DEBIAN/control"

DEB_PATH="${OUTPUT_DIR}/${PKG_NAME}_${VERSION}-${REVISION}_${ARCH}.deb"
dpkg-deb --build --root-owner-group "${STAGE}" "${DEB_PATH}"
echo "Generated quick APPLaunch Debian package: ${DEB_PATH}"
