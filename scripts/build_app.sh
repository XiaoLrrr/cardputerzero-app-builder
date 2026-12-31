#!/usr/bin/env bash
# Universal CardputerZero ARM64 .deb builder.
# Supports arbitrary public/private custom software repositories and auto-detects:
#   1. docker-deb   : packaging/docker/package_deb.sh (Cap-LoRa-1262-GPS, Cap-CC1101-NFC, ...)
#   2. deb-script   : packaging/deb/package_deb.sh    (Music, Files, Recorder, Compass, Piano, ...)
#   3. cmake-preset : CMakePresets.json (cp0-cross-package / cp0-cross) or root ./package_deb.sh (Template, Camera, ...)
#   4. meta-env     : packaging/meta.env + packaging/stage.sh (AppBuilder examples / lightweight apps)
#   5. custom       : user-provided CUSTOM_COMMAND with full ARM64 toolchain + BSP ready
set -euo pipefail
export LC_ALL=C

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILDER_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

REPO_URL="${REPO_URL:-}"
REPO_REF="${REPO_REF:-}"
SUBDIR="${SUBDIR:-}"
BUILD_MODE="${BUILD_MODE:-auto}"
BSP_VERSION="${BSP_VERSION:-v0.0.4}"
BSP_URL="${BSP_URL:-}"
BSP_SHA256="${BSP_SHA256:-}"
EXTRA_APT_PACKAGES="${EXTRA_APT_PACKAGES:-}"
CMAKE_ARGS="${CMAKE_ARGS:-}"
CUSTOM_COMMAND="${CUSTOM_COMMAND:-}"
CUSTOM_REPO_TOKEN="${CUSTOM_REPO_TOKEN:-}"
BSP_CACHE_DIR="${BSP_CACHE_DIR:-${HOME}/.cache/cp0-bsp}"
WORK_ROOT="${WORK_ROOT:-${PWD}/work}"
OUT_DIR="${OUT_DIR:-${PWD}/out}"
SKIP_APT_INSTALL="${SKIP_APT_INSTALL:-0}"
PARALLEL="${PARALLEL:-$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}"
APP_ID="${APP_ID:-}"
APP_DISPLAY_NAME="${APP_DISPLAY_NAME:-}"

KNOWN_BSP_V004_SHA256="e51b6eb803ed08f450e459efbfe62dd0341440846f3be9d01da861fe6cfdebb0"

log() {
    printf '[cp0-builder %s] %s\n' "$(date -u '+%H:%M:%S')" "$*"
}

die() {
    printf '[cp0-builder ERROR] %s\n' "$*" >&2
    exit 1
}

trim() {
    local s="$1"
    s="${s#"${s%%[![:space:]]*}"}"
    s="${s%"${s##*[![:space:]]}"}"
    printf '%s' "$s"
}

run_sudo() {
    if [[ "${EUID:-$(id -u)}" -eq 0 ]]; then
        "$@"
    elif command -v sudo >/dev/null 2>&1; then
        sudo "$@"
    else
        die "Root privileges or sudo required to run: $*"
    fi
}

normalize_repo_url() {
    local raw
    raw="$(trim "$1")"
    [[ -n "${raw}" ]] || die "REPO_URL is required (e.g. https://github.com/CardputerZero/Cap-LoRa-1262-GPS or owner/repo)"

    # Allow GitHub owner/repo shorthand.
    if [[ "${raw}" =~ ^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$ ]]; then
        raw="https://github.com/${raw}.git"
    fi

    if [[ ! "${raw}" =~ ^https?:// ]]; then
        die "REPO_URL must be an http(s) URL or GitHub owner/repo shorthand, got: ${raw}"
    fi

    printf '%s' "${raw}"
}

derive_slug() {
    local url="$1"
    local base="${url%/}"
    base="${base%.git}"
    base="${base##*/}"
    base="$(printf '%s' "${base}" | tr '[:upper:]' '[:lower:]' | sed -E 's/[^a-z0-9._-]+/-/g; s/^-+//; s/-+$//')"
    printf '%s' "${base:-cp0-app}"
}

git_auth_args=()
setup_git_auth() {
    local url="$1"
    git_auth_args=()
    if [[ -n "${CUSTOM_REPO_TOKEN}" && "${url}" == https://github.com/* ]]; then
        local b64
        b64="$(printf 'x-access-token:%s' "${CUSTOM_REPO_TOKEN}" | base64 | tr -d '\r\n')"
        git_auth_args=(-c "http.https://github.com/.extraheader=AUTHORIZATION: basic ${b64}")
        log "Configured GitHub token auth for cloning custom repository."
    fi
}

clone_repository() {
    local url="$1"
    local ref="$2"
    local dest="$3"

    rm -rf "${dest}"
    mkdir -p "$(dirname "${dest}")"

    if [[ -z "${ref}" ]]; then
        log "Cloning default branch of ${url} ..."
        git ${git_auth_args[@]+"${git_auth_args[@]}"} clone --depth=1 --recurse-submodules "${url}" "${dest}"
    else
        log "Cloning ${url} (ref=${ref}) ..."
        if ! git ${git_auth_args[@]+"${git_auth_args[@]}"} clone --depth=1 --branch "${ref}" --recurse-submodules "${url}" "${dest}" 2>/dev/null; then
            log "Direct branch/tag shallow clone did not match '${ref}'; trying full clone + checkout (commit SHA / custom ref) ..."
            rm -rf "${dest}"
            git ${git_auth_args[@]+"${git_auth_args[@]}"} clone --recurse-submodules "${url}" "${dest}"
            git -C "${dest}" ${git_auth_args[@]+"${git_auth_args[@]}"} fetch --all --tags --prune || true
            git -C "${dest}" checkout "${ref}"
            git -C "${dest}" ${git_auth_args[@]+"${git_auth_args[@]}"} submodule update --init --recursive
        fi
    fi
}

detect_build_mode() {
    local dir="$1"
    if [[ -f "${dir}/packaging/docker/package_deb.sh" ]]; then
        echo "docker-deb"
        return 0
    fi
    if [[ -f "${dir}/packaging/deb/package_deb.sh" ]]; then
        echo "deb-script"
        return 0
    fi
    if [[ -f "${dir}/CMakePresets.json" ]] && grep -q '"cp0-cross' "${dir}/CMakePresets.json"; then
        echo "cmake-preset"
        return 0
    fi
    if [[ -f "${dir}/packaging/meta.env" && -f "${dir}/packaging/stage.sh" ]]; then
        echo "meta-env"
        return 0
    fi
    if [[ -f "${dir}/package_deb.sh" ]]; then
        echo "cmake-preset"
        return 0
    fi
    return 1
}

configure_arm64_apt_sources() {
    if ! command -v dpkg >/dev/null 2>&1 || ! command -v apt-get >/dev/null 2>&1; then
        return 0
    fi

    if ! dpkg --print-foreign-architectures | grep -qx 'arm64'; then
        run_sudo dpkg --add-architecture arm64
    fi

    if [[ -f /etc/apt/sources.list.d/ubuntu.sources ]]; then
        if ! grep -q '^Architectures:' /etc/apt/sources.list.d/ubuntu.sources; then
            run_sudo sed -i '/^Types: deb$/a Architectures: amd64' /etc/apt/sources.list.d/ubuntu.sources
        fi
        if [[ ! -f /etc/apt/sources.list.d/ubuntu-arm64.sources ]]; then
            local codename
            codename="$(. /etc/os-release && printf '%s' "${VERSION_CODENAME:-noble}")"
            run_sudo tee /etc/apt/sources.list.d/ubuntu-arm64.sources >/dev/null <<EOF
Types: deb
URIs: http://ports.ubuntu.com/ubuntu-ports
Suites: ${codename} ${codename}-updates ${codename}-backports ${codename}-security
Components: main universe restricted multiverse
Architectures: arm64
Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg
EOF
        fi
    fi
}

install_apt_packages() {
    local mode="$1"
    if [[ "${SKIP_APT_INSTALL}" == "1" ]]; then
        log "SKIP_APT_INSTALL=1; skipping apt-get install."
        return 0
    fi
    if ! command -v apt-get >/dev/null 2>&1; then
        log "apt-get not available; assuming host dependencies are pre-installed."
        return 0
    fi

    local pkgs=()
    local need_arm64_apt=0

    case "${mode}" in
        docker-deb)
            pkgs=(ca-certificates curl dpkg-dev binutils file python3)
            ;;
        deb-script)
            need_arm64_apt=1
            pkgs=(
                build-essential
                cmake
                ninja-build
                dpkg-dev
                binutils-aarch64-linux-gnu
                gcc-aarch64-linux-gnu
                g++-aarch64-linux-gnu
                git
                pkg-config
                python3
                python3-venv
                curl
                file
                zlib1g-dev
                zlib1g:arm64
            )
            ;;
        cmake-preset)
            pkgs=(
                build-essential
                cmake
                ninja-build
                dpkg-dev
                binutils-aarch64-linux-gnu
                gcc-aarch64-linux-gnu
                g++-aarch64-linux-gnu
                git
                pkg-config
                python3
                python3-venv
                curl
                file
            )
            ;;
        meta-env)
            pkgs=(
                build-essential
                cmake
                ninja-build
                dpkg-dev
                fakeroot
                binutils-aarch64-linux-gnu
                gcc-aarch64-linux-gnu
                g++-aarch64-linux-gnu
                git
                pkg-config
                python3
                python3-venv
                curl
                file
            )
            ;;
        custom)
            need_arm64_apt=1
            pkgs=(
                build-essential
                cmake
                ninja-build
                dpkg-dev
                fakeroot
                binutils-aarch64-linux-gnu
                gcc-aarch64-linux-gnu
                g++-aarch64-linux-gnu
                git
                pkg-config
                python3
                python3-venv
                curl
                file
                zlib1g-dev
                zlib1g:arm64
            )
            ;;
    esac

    local extra_arr=()
    if [[ -n "${EXTRA_APT_PACKAGES}" ]]; then
        read -r -a extra_arr <<< "${EXTRA_APT_PACKAGES}"
        pkgs+=("${extra_arr[@]}")
        if [[ "${EXTRA_APT_PACKAGES}" == *":arm64"* ]]; then
            need_arm64_apt=1
        fi
    fi

    if [[ "${need_arm64_apt}" == "1" ]]; then
        configure_arm64_apt_sources
    fi

    log "Installing apt packages: ${pkgs[*]}"
    run_sudo env DEBIAN_FRONTEND=noninteractive apt-get update
    run_sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends "${pkgs[@]}"
}

ensure_modern_cmake() {
    local min_major=3
    local min_minor=31
    local cur_ver=""
    if command -v cmake >/dev/null 2>&1; then
        cur_ver="$(cmake --version | head -n1 | awk '{print $3}')"
    fi

    local need_install=0
    if [[ -z "${cur_ver}" ]]; then
        need_install=1
    else
        local maj min
        maj="$(printf '%s' "${cur_ver}" | cut -d. -f1)"
        min="$(printf '%s' "${cur_ver}" | cut -d. -f2)"
        if (( maj < min_major || (maj == min_major && min < min_minor) )); then
            need_install=1
        fi
    fi

    if [[ "${need_install}" == "1" ]]; then
        log "System cmake (${cur_ver:-missing}) < ${min_major}.${min_minor}; installing cmake~=3.31 in isolated venv ..."
        local venv_dir="/tmp/cp0-cmake-venv"
        if [[ ! -x "${venv_dir}/bin/cmake" ]]; then
            python3 -m venv "${venv_dir}"
            "${venv_dir}/bin/pip" install --quiet --upgrade pip
            "${venv_dir}/bin/pip" install --quiet "cmake>=3.31,<4.0"
        fi
        export PATH="${venv_dir}/bin:${PATH}"
        log "Active cmake: $(cmake --version | head -n1)"
    else
        log "System cmake satisfies requirement: ${cur_ver}"
    fi
}

prepare_bsp_archive() {
    if [[ -z "${BSP_VERSION}" || "${BSP_VERSION}" == "none" ]]; then
        return 0
    fi

    local cache_key="${BSP_VERSION//[^a-zA-Z0-9._-]/_}"
    local url="${BSP_URL:-https://github.com/CardputerZero/M5CardputerZero-UserDemo/releases/download/${BSP_VERSION}/sdk_bsp.tar.gz}"
    local expected_sha="${BSP_SHA256}"
    if [[ -z "${expected_sha}" && "${BSP_VERSION}" == "v0.0.4" ]]; then
        expected_sha="${KNOWN_BSP_V004_SHA256}"
    fi

    mkdir -p "${BSP_CACHE_DIR}"
    local archive="${BSP_CACHE_DIR}/sdk_bsp-${cache_key}.tar.gz"
    local stamp="${archive}.validated-sha256"

    if [[ ! -f "${archive}" ]]; then
        log "Downloading CardputerZero BSP ${BSP_VERSION} from ${url} ..."
        if ! curl --fail --location --retry 3 --continue-at - --output "${archive}.part" "${url}"; then
            rm -f "${archive}.part"
            curl --fail --location --retry 3 --output "${archive}.part" "${url}"
        fi
        rm -f "${stamp}"
        mv "${archive}.part" "${archive}"
    else
        log "Reusing cached CardputerZero BSP archive: ${archive}"
    fi

    local actual_sha=""
    if [[ -f "${stamp}" && ! "${archive}" -nt "${stamp}" ]]; then
        actual_sha="$(<"${stamp}")"
    fi
    if [[ -z "${actual_sha}" ]]; then
        actual_sha="$(sha256sum "${archive}" | awk '{print $1}')"
        printf '%s\n' "${actual_sha}" > "${stamp}"
    fi

    if [[ -n "${expected_sha}" && "${actual_sha}" != "${expected_sha}" ]]; then
        rm -f "${archive}" "${stamp}"
        die "BSP checksum mismatch for ${BSP_VERSION}: expected ${expected_sha}, got ${actual_sha}"
    fi

    export CP0_BSP_ARCHIVE="${archive}"
    export CP0_BSP_ARCHIVE_STAMP="${stamp}"
    export CP0_BSP_SHA256="${actual_sha}"
    export BSP_SHA256="${actual_sha}"
    export BSP_URL="${url}"
    log "BSP ${BSP_VERSION} verified (sha256=${actual_sha:0:16}...)"
}

extract_bsp_sysroot() {
    local target_sysroot="$1"
    [[ -n "${CP0_BSP_ARCHIVE:-}" && -f "${CP0_BSP_ARCHIVE}" ]] || die "BSP archive not prepared"

    if [[ -d "${target_sysroot}/usr/include" && -d "${target_sysroot}/usr/lib" ]]; then
        log "Reusing extracted BSP sysroot at ${target_sysroot}"
        return 0
    fi

    log "Extracting BSP sysroot to ${target_sysroot} ..."
    local tmp_dir="${target_sysroot}.extracting"
    rm -rf "${tmp_dir}" "${target_sysroot}"
    mkdir -p "${tmp_dir}"
    tar -xzf "${CP0_BSP_ARCHIVE}" -C "${tmp_dir}"

    if [[ -d "${tmp_dir}/usr/include" && -d "${tmp_dir}/usr/lib" ]]; then
        mv "${tmp_dir}" "${target_sysroot}"
    else
        # Handle archives with a single wrapper directory.
        local found=""
        for d in "${tmp_dir}"/*; do
            if [[ -d "${d}/usr/include" && -d "${d}/usr/lib" ]]; then
                found="${d}"
                break
            fi
        done
        [[ -n "${found}" ]] || die "Unexpected BSP archive layout (missing usr/include or usr/lib)"
        mv "${found}" "${target_sysroot}"
        rm -rf "${tmp_dir}"
    fi
}

overlay_arm64_dev_into_sysroot() {
    local sysroot="$1"
    # Mirror optional arm64 dev headers/unversioned linker symlinks (e.g. cjson, libv4l2 for Camera)
    # without overwriting core BSP libraries.
    if [[ -d /usr/include/cjson && ! -d "${sysroot}/usr/include/cjson" ]]; then
        cp -a /usr/include/cjson "${sysroot}/usr/include/"
    fi
    if [[ -f /usr/lib/aarch64-linux-gnu/libcjson.so && ! -e "${sysroot}/usr/lib/aarch64-linux-gnu/libcjson.so" ]]; then
        cp -a /usr/lib/aarch64-linux-gnu/libcjson.so* "${sysroot}/usr/lib/aarch64-linux-gnu/" || true
    fi
    if compgen -G "/usr/include/libv4l*.h" >/dev/null && ! compgen -G "${sysroot}/usr/include/libv4l*.h" >/dev/null; then
        cp -a /usr/include/libv4l*.h "${sysroot}/usr/include/"
    fi
    for lib in libv4l2 libv4lconvert; do
        if [[ -e "/usr/lib/aarch64-linux-gnu/${lib}.so" && ! -e "${sysroot}/usr/lib/aarch64-linux-gnu/${lib}.so" ]]; then
            cp -a "/usr/lib/aarch64-linux-gnu/${lib}.so"* "${sysroot}/usr/lib/aarch64-linux-gnu/" || true
        fi
    done
}

build_docker_deb() {
    local work_dir="$1"
    command -v docker >/dev/null 2>&1 || die "docker CLI is required for build_mode=docker-deb"
    docker info >/dev/null 2>&1 || die "Docker daemon is not running or inaccessible"

    prepare_bsp_archive
    if [[ -n "${CP0_BSP_ARCHIVE:-}" ]]; then
        local cache_key="${BSP_VERSION//[^a-zA-Z0-9._-]/_}"
        local docker_cache="${work_dir}/build/docker-cache"
        mkdir -p "${docker_cache}"
        cp --reflink=auto -f "${CP0_BSP_ARCHIVE}" "${docker_cache}/sdk_bsp-${cache_key}.tar.gz"
        cp -f "${CP0_BSP_ARCHIVE_STAMP}" "${docker_cache}/sdk_bsp-${cache_key}.tar.gz.validated-sha256"
    fi

    chmod +x "${work_dir}/packaging/docker/package_deb.sh"
    [[ -f "${work_dir}/packaging/docker/build_package.sh" ]] && chmod +x "${work_dir}/packaging/docker/build_package.sh"
    [[ -f "${work_dir}/packaging/deb/package_deb.sh" ]] && chmod +x "${work_dir}/packaging/deb/package_deb.sh"

    local script_args=()
    if grep -q -- '--clean' "${work_dir}/packaging/docker/package_deb.sh"; then
        script_args+=(--clean)
    fi

    log "Executing ./packaging/docker/package_deb.sh ${script_args[*]:-} (PARALLEL=${PARALLEL}) ..."
    local docker_bsp_version="${BSP_VERSION}"
    if [[ "${docker_bsp_version}" == "none" ]]; then
        docker_bsp_version=""
    fi
    (
        cd "${work_dir}"
        BSP_VERSION="${docker_bsp_version}" \
        BSP_URL="${BSP_URL}" \
        BSP_SHA256="${BSP_SHA256}" \
        PARALLEL="${PARALLEL}" \
            ./packaging/docker/package_deb.sh ${script_args[@]+"${script_args[@]}"}
    )
}

build_deb_script() {
    local work_dir="$1"

    if [[ -f "${work_dir}/bootstrap.sh" ]]; then
        chmod +x "${work_dir}/bootstrap.sh"
        log "Running ./bootstrap.sh ..."
        (cd "${work_dir}" && ./bootstrap.sh)
    elif [[ -f "${work_dir}/fetch_repos.py" ]]; then
        log "Running python3 fetch_repos.py ..."
        (cd "${work_dir}" && python3 fetch_repos.py)
    fi

    chmod +x "${work_dir}/packaging/deb/package_deb.sh"

    local extra_env=()
    if grep -qE '[A-Z0-9_]+_SYSROOT' "${work_dir}/packaging/deb/package_deb.sh" && [[ "${BSP_VERSION}" != "none" ]]; then
        prepare_bsp_archive
        local sysroot_dir="${work_dir}/.cache/sdk_bsp-src"
        extract_bsp_sysroot "${sysroot_dir}"
        local var_names
        var_names="$(grep -oE '[A-Z][A-Z0-9_]*_SYSROOT' "${work_dir}/packaging/deb/package_deb.sh" | sort -u || true)"
        for v in ${var_names}; do
            extra_env+=("${v}=${sysroot_dir}")
        done
        extra_env+=("CMAKE_SYSROOT=${sysroot_dir}" "CM0_SDK_ROOT=${sysroot_dir}")
    fi

    log "Executing ./packaging/deb/package_deb.sh (PARALLEL=${PARALLEL}) ..."
    (
        cd "${work_dir}"
        env PARALLEL="${PARALLEL}" ${extra_env[@]+"${extra_env[@]}"} ./packaging/deb/package_deb.sh
    )
}

build_cmake_preset() {
    local work_dir="$1"
    ensure_modern_cmake

    local sysroot_dir="${work_dir}/.cache/sdk_bsp-src"
    if [[ "${BSP_VERSION}" != "none" ]]; then
        prepare_bsp_archive
        extract_bsp_sysroot "${sysroot_dir}"
        overlay_arm64_dev_into_sysroot "${sysroot_dir}"
    fi

    local extra_cmake_args=()
    if [[ -n "${CMAKE_ARGS}" ]]; then
        read -r -a extra_cmake_args <<< "${CMAKE_ARGS}"
    fi

    if [[ -f "${work_dir}/package_deb.sh" ]]; then
        chmod +x "${work_dir}/package_deb.sh"
        local pass_args=()
        if [[ -d "${sysroot_dir}/usr/include" ]]; then
            if [[ "${CMAKE_ARGS}" != *"CM0_SDK_ROOT="* ]]; then
                pass_args+=("-DCM0_SDK_ROOT=${sysroot_dir}")
            fi
            if [[ "${CMAKE_ARGS}" != *"CMAKE_SYSROOT="* ]]; then
                pass_args+=("-DCMAKE_SYSROOT=${sysroot_dir}")
            fi
        fi
        pass_args+=(${extra_cmake_args[@]+"${extra_cmake_args[@]}"})
        log "Executing ./package_deb.sh ${pass_args[*]:-} ..."
        (cd "${work_dir}" && ./package_deb.sh ${pass_args[@]+"${pass_args[@]}"})
        return 0
    fi

    [[ -f "${work_dir}/CMakePresets.json" ]] || die "CMakePresets.json not found in ${work_dir}"

    local preset_info
    preset_info="$(python3 - "${work_dir}/CMakePresets.json" <<'PY'
import json, sys
data = json.load(open(sys.argv[1], encoding="utf-8"))
wf = {p["name"] for p in data.get("workflowPresets", []) if isinstance(p, dict) and "name" in p}
cfg = {p["name"] for p in data.get("configurePresets", []) if isinstance(p, dict) and "name" in p}
bld = {p["name"] for p in data.get("buildPresets", []) if isinstance(p, dict) and "name" in p}
pkg = {p["name"] for p in data.get("packagePresets", []) if isinstance(p, dict) and "name" in p}
print(
    f"HAS_WF={1 if 'cp0-cross-package' in wf else 0}",
    f"HAS_CFG={1 if 'cp0-cross' in cfg else 0}",
    f"HAS_BLD={1 if 'cp0-cross-rel' in bld else 0}",
    f"HAS_PKG={1 if 'cp0-cross-deb' in pkg else 0}",
)
PY
)"
    local HAS_WF=0 HAS_CFG=0 HAS_BLD=0 HAS_PKG=0
    eval "${preset_info}"

    if [[ "${HAS_WF}" == "1" && "${#extra_cmake_args[@]}" -eq 0 ]]; then
        log "Running cmake --workflow --preset cp0-cross-package ..."
        (cd "${work_dir}" && cmake --workflow --preset cp0-cross-package)
        return 0
    fi

    [[ "${HAS_CFG}" == "1" ]] || die "No cp0-cross preset found in CMakePresets.json"

    log "Configuring cmake --preset cp0-cross ${extra_cmake_args[*]:-} ..."
    (cd "${work_dir}" && cmake --preset cp0-cross ${extra_cmake_args[@]+"${extra_cmake_args[@]}"})

    if [[ "${HAS_BLD}" == "1" ]]; then
        log "Building cmake --build --preset cp0-cross-rel --parallel ${PARALLEL} ..."
        (cd "${work_dir}" && cmake --build --preset cp0-cross-rel --parallel "${PARALLEL}")
    else
        log "Building build/cp0-cross (Release) ..."
        (cd "${work_dir}" && cmake --build build/cp0-cross --config Release --parallel "${PARALLEL}")
    fi

    if [[ "${HAS_PKG}" == "1" ]]; then
        log "Packaging cpack --preset cp0-cross-deb ..."
        (cd "${work_dir}" && cpack --preset cp0-cross-deb)
    elif [[ -f "${work_dir}/build/cp0-cross/CPackConfig.cmake" ]]; then
        log "Packaging via CPack target ..."
        (cd "${work_dir}" && cmake --build build/cp0-cross --config Release --target package)
    fi
}

build_meta_env() {
    local work_dir="$1"

    if [[ -f "${work_dir}/packaging/ci-deps.sh" ]]; then
        chmod +x "${work_dir}/packaging/ci-deps.sh"
        log "Running packaging/ci-deps.sh ..."
        run_sudo "${work_dir}/packaging/ci-deps.sh"
    fi

    if [[ -f "${work_dir}/Cargo.toml" ]] && ! command -v cargo >/dev/null 2>&1; then
        log "Cargo.toml detected; installing Rust toolchain + aarch64-unknown-linux-gnu target ..."
        curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y --default-toolchain stable
        export PATH="${HOME}/.cargo/bin:${PATH}"
        rustup target add aarch64-unknown-linux-gnu
    fi

    local host_arch
    host_arch="$(uname -m)"
    local cross_env=()
    if [[ "${host_arch}" != "aarch64" && "${host_arch}" != "arm64" ]]; then
        cross_env=(
            "CROSS_COMPILE=aarch64-linux-gnu-"
            "CC=aarch64-linux-gnu-gcc"
            "CXX=aarch64-linux-gnu-g++"
            "AR=aarch64-linux-gnu-ar"
            "STRIP=aarch64-linux-gnu-strip"
            "ARCH=arm64"
        )
    fi

    chmod +x "${BUILDER_ROOT}/scripts/pack_meta_env.sh"
    log "Running pack_meta_env.sh on ${work_dir} ..."
    env ${cross_env[@]+"${cross_env[@]}"} "${BUILDER_ROOT}/scripts/pack_meta_env.sh" "${work_dir}" --output-dir "${work_dir}/dist"
}

build_custom() {
    local work_dir="$1"
    [[ -n "${CUSTOM_COMMAND}" ]] || die "BUILD_MODE=custom requires CUSTOM_COMMAND"

    ensure_modern_cmake
    local sysroot_dir="${work_dir}/.cache/sdk_bsp-src"
    if [[ "${BSP_VERSION}" != "none" ]]; then
        prepare_bsp_archive
        extract_bsp_sysroot "${sysroot_dir}"
        overlay_arm64_dev_into_sysroot "${sysroot_dir}"
        export CP0_BSP_SYSROOT="${sysroot_dir}"
        export CM0_SDK_ROOT="${sysroot_dir}"
        export CMAKE_SYSROOT="${sysroot_dir}"
    fi

    export WORK_DIR="${work_dir}"
    export SRC_DIR
    export OUT_DIR
    export PARALLEL
    log "Executing CUSTOM_COMMAND in ${work_dir} ..."
    (cd "${work_dir}" && bash -euo pipefail -c "${CUSTOM_COMMAND}")
}

collect_and_verify_artifacts() {
    local work_dir="$1"
    local out_dir="$2"
    local mode="$3"

    rm -rf "${out_dir}"
    mkdir -p "${out_dir}"

    local deb_files=()
    while IFS= read -r -d '' f; do
        deb_files+=("$f")
    done < <(
        find "${work_dir}" -maxdepth 4 \
            \( -name '.git' -o -name '.cache' -o -name 'dependencies' -o -name 'deb-root*' -o -name 'docker-cache' \) -prune \
            -o -type f -name '*.deb' -print0 | sort -z
    )

    local copied_debs=()
    for deb in "${deb_files[@]}"; do
        local bn
        bn="$(basename "${deb}")"
        if [[ ! -f "${out_dir}/${bn}" ]]; then
            cp -f "${deb}" "${out_dir}/${bn}"
            copied_debs+=("${out_dir}/${bn}")
        fi
    done

    # Also collect standalone AArch64 ELF binaries (and sidecar files) placed in dist/.
    local copied_bins=()
    if [[ -d "${work_dir}/dist" ]]; then
        while IFS= read -r -d '' f; do
            local bn
            bn="$(basename "${f}")"
            [[ "${bn}" == *.deb || "${bn}" == "SHA256SUMS"* ]] && continue
            if readelf -h "${f}" 2>/dev/null | grep -qi 'AArch64'; then
                cp -f "${f}" "${out_dir}/${bn}"
                chmod +x "${out_dir}/${bn}"
                copied_bins+=("${out_dir}/${bn}")
            elif [[ "${bn}" == *.sf2 || "${bn}" == *.bin ]]; then
                cp -f "${f}" "${out_dir}/${bn}"
            fi
        done < <(find "${work_dir}/dist" -maxdepth 2 -type f -print0 | sort -z)
    fi

    if [[ "${#copied_debs[@]}" -eq 0 && "${#copied_bins[@]}" -eq 0 ]]; then
        die "Build completed but produced neither .deb packages nor AArch64 binaries under ${work_dir}."
    fi

    (
        cd "${out_dir}"
        find . -maxdepth 1 -type f ! -name 'SHA256SUMS.txt' ! -name 'build-summary.md' ! -name 'build-meta.json' -printf '%P\n' \
            | sort \
            | xargs -r sha256sum > SHA256SUMS.txt
    )

    # Generate Markdown summary + JSON metadata.
    local summary="${out_dir}/build-summary.md"
    {
        echo "## CardputerZero Build Summary — ${APP_DISPLAY_NAME:-${REPO_SLUG}}"
        echo ""
        echo "| Field | Value |"
        echo "| --- | --- |"
        echo "| Repository | \`${DISPLAY_REPO_URL}\` |"
        echo "| Ref / Branch | \`${REPO_REF:-default}\` |"
        echo "| Commit | \`${COMMIT_SHORT}\` (${COMMIT_SUBJECT}) |"
        if [[ -n "${SUBDIR}" ]]; then
            echo "| Subdir | \`${SUBDIR}\` |"
        fi
        echo "| Build Mode | \`${mode}\` |"
        echo "| BSP Version | \`${BSP_VERSION}\` |"
        echo "| Built At (UTC) | \`${BUILD_TIMESTAMP_UTC}\` |"
        echo ""
        echo "### Produced Packages & Binaries"
        echo ""
        echo "| File | Package | Version | Arch | Size | SHA256 (prefix) |"
        echo "| --- | --- | --- | --- | --- | --- |"

        for deb in ${copied_debs[@]+"${copied_debs[@]}"}; do
            local bn pkg ver arch sz sha
            bn="$(basename "${deb}")"
            pkg="$(dpkg-deb --field "${deb}" Package 2>/dev/null || echo '-')"
            ver="$(dpkg-deb --field "${deb}" Version 2>/dev/null || echo '-')"
            arch="$(dpkg-deb --field "${deb}" Architecture 2>/dev/null || echo '-')"
            sz="$(du -h "${deb}" | awk '{print $1}')"
            sha="$(sha256sum "${deb}" | awk '{print substr($1,1,16)}')"
            echo "| \`${bn}\` | \`${pkg}\` | \`${ver}\` | \`${arch}\` | ${sz} | \`${sha}...\` |"
            if [[ "${arch}" != "arm64" && "${arch}" != "all" ]]; then
                echo "WARNING: Unexpected Debian package architecture '${arch}' in ${bn}" >&2
            fi
        done

        for bin in ${copied_bins[@]+"${copied_bins[@]}"}; do
            local bn sz sha
            bn="$(basename "${bin}")"
            sz="$(du -h "${bin}" | awk '{print $1}')"
            sha="$(sha256sum "${bin}" | awk '{print substr($1,1,16)}')"
            echo "| \`${bn}\` | _(standalone ELF)_ | - | \`arm64\` | ${sz} | \`${sha}...\` |"
        done

        if [[ "${#copied_debs[@]}" -gt 0 ]]; then
            local first_deb
            first_deb="$(basename "${copied_debs[0]}")"
            echo ""
            echo "### Install on CardputerZero"
            echo ""
            echo '```bash'
            echo "# Via SSH"
            echo "scp ${first_deb} <user>@<cardputerzero-ip>:/tmp/"
            echo "ssh <user>@<cardputerzero-ip> \"sudo apt install -y /tmp/${first_deb}\""
            echo ""
            echo "# Via ADB"
            echo "adb push ${first_deb} /tmp/"
            echo "adb shell \"sudo apt install -y /tmp/${first_deb}\""
            echo '```'

            for deb in ${copied_debs[@]+"${copied_debs[@]}"}; do
                local bn
                bn="$(basename "${deb}")"
                echo ""
                echo "<details>"
                echo "<summary>Inspect <code>${bn}</code> (dpkg-deb --info &amp; --contents)</summary>"
                echo ""
                echo '```text'
                dpkg-deb --info "${deb}" || true
                echo "--- Contents ---"
                dpkg-deb --contents "${deb}" | head -n 80 || true
                echo '```'
                echo "</details>"
            done
        fi
    } > "${summary}"

    python3 - "${out_dir}/build-meta.json" \
        "${APP_ID:-${REPO_SLUG}}" "${APP_DISPLAY_NAME:-${REPO_SLUG}}" \
        "${DISPLAY_REPO_URL}" "${REPO_REF}" "${SUBDIR}" "${mode}" \
        "${BSP_VERSION}" "${COMMIT_SHORT}" "${COMMIT_FULL}" "${BUILD_DATE}" \
        "${copied_debs[@]+"${copied_debs[@]}"}" <<'PY'
import json, os, sys
meta_path = sys.argv[1]
app_id, app_name, repo_url, repo_ref, subdir, mode, bsp_ver, commit_short, commit_full, build_date = sys.argv[2:12]
debs = [os.path.basename(p) for p in sys.argv[12:] if p]
payload = {
    "id": app_id,
    "name": app_name,
    "repo_url": repo_url,
    "ref": repo_ref,
    "subdir": subdir,
    "build_mode": mode,
    "bsp_version": bsp_ver,
    "commit_short": commit_short,
    "commit_full": commit_full,
    "build_date": build_date,
    "debs": debs,
}
with open(meta_path, "w", encoding="utf-8") as fh:
    json.dump(payload, fh, ensure_ascii=False, indent=2)
    fh.write("\n")
PY

    log "Artifacts collected in ${out_dir}:"
    ls -lh "${out_dir}"
}

main() {
    local t_start
    t_start="$(date +%s)"

    local normalized_url
    normalized_url="$(normalize_repo_url "${REPO_URL}")"
    DISPLAY_REPO_URL="${normalized_url%.git}"
    REPO_SLUG="$(derive_slug "${normalized_url}")"
    if [[ -n "${APP_ID}" ]]; then
        REPO_SLUG="${APP_ID}"
    fi
    BUILD_TIMESTAMP_UTC="$(date -u '+%Y-%m-%d %H:%M:%S UTC')"
    BUILD_DATE="$(date -u '+%Y%m%d-%H%M')"

    setup_git_auth "${normalized_url}"

    SRC_DIR="${WORK_ROOT}/${REPO_SLUG}"
    clone_repository "${normalized_url}" "${REPO_REF}" "${SRC_DIR}"

    COMMIT_FULL="$(git -C "${SRC_DIR}" rev-parse HEAD)"
    COMMIT_SHORT="$(git -C "${SRC_DIR}" rev-parse --short=8 HEAD)"
    COMMIT_SUBJECT="$(git -C "${SRC_DIR}" log -1 --format='%s' | tr -d '\r\n' | sed 's/|/\\|/g')"
    log "Checked out ${REPO_SLUG} @ ${COMMIT_SHORT} (${COMMIT_SUBJECT})"

    local work_dir="${SRC_DIR}"
    if [[ -n "${SUBDIR}" ]]; then
        [[ "${SUBDIR}" != /* && "${SUBDIR}" != *".."* ]] || die "Invalid SUBDIR: ${SUBDIR}"
        work_dir="${SRC_DIR}/${SUBDIR}"
        [[ -d "${work_dir}" ]] || die "SUBDIR not found inside repository: ${SUBDIR}"
    fi

    local effective_mode="${BUILD_MODE}"
    if [[ "${effective_mode}" == "auto" ]]; then
        if ! effective_mode="$(detect_build_mode "${work_dir}")"; then
            log "Directory contents of ${work_dir}:"
            ls -la "${work_dir}" || true
            die "Could not auto-detect CardputerZero build system in ${work_dir}. Set build_mode=custom with custom_command."
        fi
        log "Auto-detected build mode: ${effective_mode}"
    else
        log "Using explicit build mode: ${effective_mode}"
    fi

    install_apt_packages "${effective_mode}"

    case "${effective_mode}" in
        docker-deb)   build_docker_deb "${work_dir}" ;;
        deb-script)   build_deb_script "${work_dir}" ;;
        cmake-preset) build_cmake_preset "${work_dir}" ;;
        meta-env)     build_meta_env "${work_dir}" ;;
        custom)       build_custom "${work_dir}" ;;
        *)            die "Unsupported BUILD_MODE: ${effective_mode}" ;;
    esac

    collect_and_verify_artifacts "${work_dir}" "${OUT_DIR}" "${effective_mode}"

    local t_end
    t_end="$(date +%s)"
    log "Build succeeded in $((t_end - t_start))s!"

    if [[ -n "${GITHUB_OUTPUT:-}" ]]; then
        {
            echo "repo_slug=${REPO_SLUG}"
            echo "commit_short=${COMMIT_SHORT}"
            echo "build_mode=${effective_mode}"
            echo "build_date=${BUILD_DATE}"
        } >> "${GITHUB_OUTPUT}"
    fi
}

main "$@"
