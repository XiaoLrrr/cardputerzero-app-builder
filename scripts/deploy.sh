#!/usr/bin/env bash
# Deploy, uninstall, or inspect CardputerZero .deb packages over SSH or ADB.
set -euo pipefail
export LC_ALL=C

usage() {
    cat <<'EOF'
CardputerZero SSH / ADB Deploy Helper

Usage:
  scripts/deploy.sh <file.deb> [options]
  scripts/deploy.sh --from-release <tag|latest> [options]
  scripts/deploy.sh --uninstall <pkg-name-or-deb> [options]
  scripts/deploy.sh --logs [options]

Options:
  --via <ssh|adb>         Transport method (default: ssh)
  --host <user@ip>        SSH target (or env CP0_HOST, e.g. pi@192.168.1.50)
  --ssh-opts "<opts>"     Extra SSH/SCP options (or env CP0_SSH_OPTS)
  --serial <id>           ADB device serial (optional, when multiple devices attached)
  --remote-dir <dir>      Temp dir on device (default: /tmp)
  --from-release <tag>    Download .deb from GitHub Releases ('latest' or specific tag)
  --repo <owner/repo>     GitHub repo for --from-release (default: XiaoLrrr/cardputerzero-app-builder)
  --pattern <glob>        Filename pattern when downloading from release (default: *_arm64.deb)
  --uninstall <pkg|deb>   Uninstall a package on device and restart APPLaunch
  --no-restart            Do not restart APPLaunch.service after install/uninstall
  --logs                  Tail APPLaunch.service logs on device (Ctrl+C to stop)
  --dry-run               Print commands without executing
  -h, --help              Show this help

Examples:
  # Install local .deb over SSH
  scripts/deploy.sh out/cp0-ext-test_0.1.0-cp0test1_arm64.deb --host pi@192.168.1.50

  # Install over USB ADB (enable Settings -> Developer -> ADB, USB-SW -> Slave)
  scripts/deploy.sh out/cp0-ext-test_0.1.0-cp0test1_arm64.deb --via adb

  # Pull latest .deb from GitHub Releases and install via SSH
  scripts/deploy.sh --from-release latest --host pi@192.168.1.50

  # Uninstall a test package and inspect APPLaunch logs
  scripts/deploy.sh --uninstall cp0-ext-test --via adb
  scripts/deploy.sh --logs --host pi@192.168.1.50
EOF
}

VIA="ssh"
HOST="${CP0_HOST:-}"
SSH_OPTS_RAW="${CP0_SSH_OPTS:-}"
ADB_SERIAL="${ANDROID_SERIAL:-}"
REMOTE_DIR="/tmp"
FROM_RELEASE=""
GH_REPO="XiaoLrrr/cardputerzero-app-builder"
RELEASE_PATTERN="*_arm64.deb"
UNINSTALL_TARGET=""
RESTART=1
SHOW_LOGS=0
DRY_RUN=0
DEB_FILE=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --via)          VIA="$2"; shift 2 ;;
        --host)         HOST="$2"; shift 2 ;;
        --ssh-opts)     SSH_OPTS_RAW="$2"; shift 2 ;;
        --serial)       ADB_SERIAL="$2"; shift 2 ;;
        --remote-dir)   REMOTE_DIR="$2"; shift 2 ;;
        --from-release) FROM_RELEASE="$2"; shift 2 ;;
        --repo)         GH_REPO="$2"; shift 2 ;;
        --pattern)      RELEASE_PATTERN="$2"; shift 2 ;;
        --uninstall)    UNINSTALL_TARGET="$2"; shift 2 ;;
        --no-restart)   RESTART=0; shift ;;
        --logs)         SHOW_LOGS=1; shift ;;
        --dry-run)      DRY_RUN=1; shift ;;
        -h|--help)      usage; exit 0 ;;
        -*)
            echo "ERROR: Unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
        *)
            if [[ -z "${DEB_FILE}" ]]; then
                DEB_FILE="$1"
            else
                echo "ERROR: Unexpected extra argument: $1" >&2
                exit 2
            fi
            shift
            ;;
    esac
done

case "${VIA}" in
    ssh|adb) ;;
    *) echo "ERROR: --via must be 'ssh' or 'adb', got '${VIA}'" >&2; exit 2 ;;
esac

SSH_OPTS=()
if [[ -n "${SSH_OPTS_RAW}" ]]; then
    read -r -a SSH_OPTS <<< "${SSH_OPTS_RAW}"
fi

ADB_BIN="adb"
if ! command -v "${ADB_BIN}" >/dev/null 2>&1; then
    for cand in \
        "${HOME}/android-sdk/platform-tools/adb" \
        "${HOME}/Android/Sdk/platform-tools/adb" \
        "/usr/local/bin/adb"; do
        if [[ -x "${cand}" ]]; then
            ADB_BIN="${cand}"
            break
        fi
    done
fi
ADB_CMD=("${ADB_BIN}")
if [[ -n "${ADB_SERIAL}" ]]; then
    ADB_CMD+=(-s "${ADB_SERIAL}")
fi

run_cmd() {
    printf '+ %s\n' "$*"
    if [[ "${DRY_RUN}" == "0" ]]; then
        "$@"
    fi
}

require_transport() {
    if [[ "${VIA}" == "ssh" ]]; then
        [[ -n "${HOST}" ]] || { echo "ERROR: --host <user@ip> (or CP0_HOST) is required for --via ssh" >&2; exit 2; }
        command -v ssh >/dev/null 2>&1 || { echo "ERROR: ssh not found" >&2; exit 1; }
        command -v scp >/dev/null 2>&1 || { echo "ERROR: scp not found" >&2; exit 1; }
    else
        if [[ "${DRY_RUN}" == "0" ]]; then
            command -v "${ADB_BIN}" >/dev/null 2>&1 || { echo "ERROR: adb not found (install Android Platform-Tools)" >&2; exit 1; }
            local state
            state="$("${ADB_CMD[@]}" get-state 2>/dev/null || true)"
            if [[ "${state}" != "device" ]]; then
                echo "ERROR: No ready ADB device detected (state='${state:-none}')." >&2
                echo "Check: USB-SW slider -> Left (Slave), USB-C on right side, Settings -> Developer -> ADB ON." >&2
                exit 1
            fi
        fi
    fi
}

remote_exec() {
    local cmd="$1"
    if [[ "${VIA}" == "ssh" ]]; then
        run_cmd ssh ${SSH_OPTS[@]+"${SSH_OPTS[@]}"} "${HOST}" "${cmd}"
    else
        run_cmd "${ADB_CMD[@]}" shell "${cmd}"
    fi
}

remote_push() {
    local local_path="$1"
    local remote_path="$2"
    if [[ "${VIA}" == "ssh" ]]; then
        run_cmd scp ${SSH_OPTS[@]+"${SSH_OPTS[@]}"} "${local_path}" "${HOST}:${remote_path}"
    else
        run_cmd "${ADB_CMD[@]}" push "${local_path}" "${remote_path}"
    fi
}

require_transport

if [[ "${SHOW_LOGS}" == "1" ]]; then
    remote_exec "sudo journalctl -u APPLaunch.service -n 80 -f"
    exit 0
fi

if [[ -n "${UNINSTALL_TARGET}" ]]; then
    PKG="${UNINSTALL_TARGET}"
    if [[ -f "${UNINSTALL_TARGET}" && "${UNINSTALL_TARGET}" == *.deb ]]; then
        PKG="$(dpkg-deb --field "${UNINSTALL_TARGET}" Package)"
    fi
    cmd="sudo dpkg -r '${PKG}'"
    if [[ "${RESTART}" == "1" ]]; then
        cmd="${cmd} && sudo systemctl restart APPLaunch.service"
    fi
    echo "==> Uninstalling '${PKG}' via ${VIA} ..."
    remote_exec "${cmd}"
    echo "==> Done."
    exit 0
fi

TMP_DL_DIR=""
cleanup() {
    if [[ -n "${TMP_DL_DIR}" && -d "${TMP_DL_DIR}" ]]; then
        rm -rf "${TMP_DL_DIR}"
    fi
}
trap cleanup EXIT

if [[ -n "${FROM_RELEASE}" ]]; then
    command -v gh >/dev/null 2>&1 || { echo "ERROR: gh CLI is required for --from-release" >&2; exit 1; }
    TMP_DL_DIR="$(mktemp -d -t cp0-deploy-dl-XXXXXXXX)"
    if [[ "${FROM_RELEASE}" == "latest" ]]; then
        echo "==> Downloading latest release (${RELEASE_PATTERN}) from ${GH_REPO} ..."
        run_cmd gh release download -R "${GH_REPO}" --pattern "${RELEASE_PATTERN}" --dir "${TMP_DL_DIR}"
    else
        echo "==> Downloading release '${FROM_RELEASE}' (${RELEASE_PATTERN}) from ${GH_REPO} ..."
        run_cmd gh release download "${FROM_RELEASE}" -R "${GH_REPO}" --pattern "${RELEASE_PATTERN}" --dir "${TMP_DL_DIR}"
    fi
    if [[ "${DRY_RUN}" == "1" ]]; then
        DEB_FILE="${TMP_DL_DIR}/example_arm64.deb"
    else
        shopt -s nullglob
        matches=("${TMP_DL_DIR}"/*.deb)
        shopt -u nullglob
        if [[ "${#matches[@]}" -eq 0 ]]; then
            echo "ERROR: No .deb matched '${RELEASE_PATTERN}' in release '${FROM_RELEASE}'" >&2
            exit 1
        fi
        DEB_FILE="${matches[0]}"
        echo "==> Selected downloaded package: $(basename "${DEB_FILE}")"
    fi
fi

if [[ -z "${DEB_FILE}" ]]; then
    echo "ERROR: Please provide a .deb file, --from-release, --uninstall, or --logs" >&2
    usage >&2
    exit 2
fi

if [[ "${DRY_RUN}" == "0" && ! -f "${DEB_FILE}" ]]; then
    echo "ERROR: File not found: ${DEB_FILE}" >&2
    exit 1
fi

DEB_BASENAME="$(basename "${DEB_FILE}")"
REMOTE_DEB="${REMOTE_DIR%/}/${DEB_BASENAME}"

echo "==> Pushing ${DEB_BASENAME} to ${REMOTE_DEB} via ${VIA} ..."
remote_push "${DEB_FILE}" "${REMOTE_DEB}"

INSTALL_CMD="sudo apt install -y --no-install-recommends '${REMOTE_DEB}' || (sudo dpkg -i '${REMOTE_DEB}' && sudo apt-get install -f -y)"
if [[ "${RESTART}" == "1" ]]; then
    INSTALL_CMD="(${INSTALL_CMD}) && sudo systemctl restart APPLaunch.service"
fi

echo "==> Installing on CardputerZero ..."
remote_exec "${INSTALL_CMD}"
echo "==> Installed ${DEB_BASENAME} successfully."
