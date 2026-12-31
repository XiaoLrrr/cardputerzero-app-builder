#!/usr/bin/env bash
# Package an AppBuilder-style project (packaging/meta.env + packaging/stage.sh)
# into an APPLaunch-compatible Debian package (.deb).
set -euo pipefail

SKIP_BUILD=0
OUTPUT_DIR=""
APP_DIR=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --skip-build) SKIP_BUILD=1; shift ;;
        --output-dir) OUTPUT_DIR="$2"; shift 2 ;;
        -h|--help)
            echo "Usage: $0 <app_dir> [--skip-build] [--output-dir DIR]"
            exit 0
            ;;
        -*)
            echo "Unknown option: $1" >&2
            exit 2
            ;;
        *)
            if [[ -z "${APP_DIR}" ]]; then
                APP_DIR="$1"
            else
                echo "Unexpected argument: $1" >&2
                exit 2
            fi
            shift
            ;;
    esac
done

if [[ -z "${APP_DIR}" ]]; then
    echo "Usage: $0 <app_dir> [--skip-build] [--output-dir DIR]" >&2
    exit 2
fi

APP_DIR="$(cd "${APP_DIR}" && pwd)"
PKG_DIR="${APP_DIR}/packaging"
OUTPUT_DIR="${OUTPUT_DIR:-${APP_DIR}/dist}"

if [[ ! -f "${PKG_DIR}/meta.env" ]]; then
    echo "ERROR: ${PKG_DIR}/meta.env not found" >&2
    exit 1
fi

# shellcheck disable=SC1091
source "${PKG_DIR}/meta.env"

: "${PKG_NAME:?PKG_NAME is required in packaging/meta.env}"
: "${PKG_VERSION:?PKG_VERSION is required in packaging/meta.env}"
: "${PKG_REVISION:=m5stack1}"
: "${PKG_DESC:?PKG_DESC is required in packaging/meta.env}"
: "${PKG_DEPENDS:=}"
: "${APP_NAME:=${PKG_NAME}}"
: "${APP_EXEC:?APP_EXEC is required in packaging/meta.env}"
: "${APP_TERMINAL:=false}"
: "${APP_ICON:=share/images/${PKG_NAME}.png}"
: "${APP_SYSPLAUSE:=true}"
: "${PKG_MAINTAINER:=CardputerZero Developer <dev@cardputer.local>}"
: "${PKG_HOMEPAGE:=https://github.com/CardputerZero}"

ARCH="${PKG_ARCH:-arm64}"
INSTALL_PREFIX="/usr/share/APPLaunch"
APP_INSTALL_DIR="${INSTALL_PREFIX}/apps/${PKG_NAME}"

mkdir -p "${OUTPUT_DIR}"

echo "==[ meta-env pack: ${PKG_NAME} ${PKG_VERSION}-${PKG_REVISION} (${ARCH}) ]=="

if [[ "${SKIP_BUILD}" -eq 0 && -f "${PKG_DIR}/build.sh" ]]; then
    chmod +x "${PKG_DIR}/build.sh"
    echo "-- Running packaging/build.sh"
    (cd "${APP_DIR}" && "${PKG_DIR}/build.sh")
fi

if [[ ! -f "${PKG_DIR}/stage.sh" ]]; then
    echo "ERROR: ${PKG_DIR}/stage.sh not found" >&2
    exit 1
fi
chmod +x "${PKG_DIR}/stage.sh"

STAGE="$(mktemp -d -t cp0-meta-env-XXXXXXXX)"
trap 'rm -rf "${STAGE}"' EXIT
chmod 755 "${STAGE}"

mkdir -p \
    "${STAGE}/DEBIAN" \
    "${STAGE}${INSTALL_PREFIX}/applications" \
    "${STAGE}${INSTALL_PREFIX}/bin" \
    "${STAGE}${INSTALL_PREFIX}/share/images" \
    "${STAGE}${APP_INSTALL_DIR}"

if [[ -f "${PKG_DIR}/icon.png" ]]; then
    cp "${PKG_DIR}/icon.png" "${STAGE}${INSTALL_PREFIX}/share/images/${PKG_NAME}.png"
fi

echo "-- Running packaging/stage.sh"
export STAGE INSTALL_PREFIX APP_INSTALL_DIR PKG_NAME
(cd "${APP_DIR}" && "${PKG_DIR}/stage.sh")

DESKTOP_OUT="${STAGE}${INSTALL_PREFIX}/applications/${PKG_NAME}.desktop"
if [[ -f "${PKG_DIR}/app.desktop.in" ]]; then
    sed \
        -e "s|{{APP_NAME}}|${APP_NAME}|g" \
        -e "s|{{APP_EXEC}}|${APP_EXEC}|g" \
        -e "s|{{APP_TERMINAL}}|${APP_TERMINAL}|g" \
        -e "s|{{APP_ICON}}|${APP_ICON}|g" \
        -e "s|{{APP_SYSPLAUSE}}|${APP_SYSPLAUSE}|g" \
        "${PKG_DIR}/app.desktop.in" > "${DESKTOP_OUT}"
else
    cat > "${DESKTOP_OUT}" <<EOF
[Desktop Entry]
Name=${APP_NAME}
Exec=${APP_EXEC}
Terminal=${APP_TERMINAL}
Sysplause=${APP_SYSPLAUSE}
Icon=${APP_ICON}
Type=Application
EOF
fi

PACKAGED_DATE="$(date -u '+%Y-%m-%d %H:%M:%S')"
INSTALLED_SIZE="$(du -sk "${STAGE}/usr" 2>/dev/null | awk '{print $1}' || echo 0)"
{
    echo "Package: ${PKG_NAME}"
    echo "Version: ${PKG_VERSION}-${PKG_REVISION}"
    echo "Section: APPLaunch"
    echo "Priority: optional"
    echo "Architecture: ${ARCH}"
    echo "Maintainer: ${PKG_MAINTAINER}"
    echo "Homepage: ${PKG_HOMEPAGE}"
    echo "Installed-Size: ${INSTALLED_SIZE}"
    echo "Packaged-Date: ${PACKAGED_DATE}"
    if [[ -n "${PKG_DEPENDS}" ]]; then
        echo "Depends: ${PKG_DEPENDS}"
    fi
    echo "Description: ${PKG_DESC}"
} > "${STAGE}/DEBIAN/control"

for maint_script in preinst postinst prerm postrm; do
    if [[ -f "${PKG_DIR}/${maint_script}" ]]; then
        install -m 755 "${PKG_DIR}/${maint_script}" "${STAGE}/DEBIAN/${maint_script}"
    fi
done

DEB_PATH="${OUTPUT_DIR}/${PKG_NAME}_${PKG_VERSION}-${PKG_REVISION}_${ARCH}.deb"
dpkg-deb --build --root-owner-group "${STAGE}" "${DEB_PATH}"
echo "Generated Debian package: ${DEB_PATH}"
