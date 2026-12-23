#!/usr/bin/env bash
# =============================================================================
# AI-Thinker PB-03 (PHY6222 / PHY6252) Linux GCC Environment Setup & Checker
#
# Installs the pinned official Arm GNU Toolchain (arm-none-eabi) into
# ~/.local/opt/ and symlinks binaries into ~/.local/bin/ (no sudo required),
# matching tools/gcc_build/mk/toolchain.mk auto-detection.
#
# Usage:
#   ./scripts/setup-linux-env.sh [options]
#
# Options:
#   --check               Only check environment readiness (no downloads/changes)
#   --offline <path>      Install from a local .tar.xz file or directory
#                         containing the toolchain archive (and optional .whl)
#   --mirror <base_url>   Override Arm download base URL
#   --prefix <dir>        Installation prefix (default: $HOME/.local)
#   --skip-toolchain      Skip installing Arm GNU Toolchain
#   --skip-pyserial       Skip installing optional pyserial (for UART flashing)
#   --skip-sha256         Skip SHA256 verification (only for custom archives)
#   --force               Reinstall toolchain even if already present
#   -h, --help            Show this help message
# =============================================================================

set -euo pipefail

# Pinned official Arm GNU Toolchain release (includes gcc, binutils, newlib-nano)
TOOLCHAIN_VER="14.2.rel1"
DEFAULT_BASE_URL="https://developer.arm.com/-/media/Files/downloads/gnu/${TOOLCHAIN_VER}/binrel"

SHA256_X86_64="62a63b981fe391a9cbad7ef51b17e49aeaa3e7b0d029b36ca1e9c3b2a9b78823"
SHA256_AARCH64="87330bab085dd8749d4ed0ad633674b9dc48b237b61069e3b481abd364d0a684"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
REQ_FILE="${REPO_ROOT}/tools/gcc_build/requirements.txt"

# CLI defaults
MODE_CHECK=0
OFFLINE_PATH=""
BASE_URL="${DEFAULT_BASE_URL}"
PREFIX="${HOME}/.local"
SKIP_TOOLCHAIN=0
SKIP_PYSERIAL=0
SKIP_SHA256=0
FORCE=0

TMP_DIR=""
cleanup() {
    if [[ -n "${TMP_DIR}" && -d "${TMP_DIR}" ]]; then
        rm -rf "${TMP_DIR}"
    fi
}
trap cleanup EXIT

usage() {
    cat <<EOF
Usage: $(basename "$0") [options]

One-click Linux GCC environment setup & checker for AI-Thinker PB-03 (PHY6222/PHY6252).
Pinned toolchain: Arm GNU Toolchain ${TOOLCHAIN_VER} (arm-none-eabi).

Options:
  --check               Check environment readiness only (no downloads or changes)
  --offline <path>      Install from local .tar.xz archive or directory containing it
  --mirror <base_url>   Override download base URL (default: developer.arm.com)
  --prefix <dir>        Install prefix (default: \$HOME/.local -> opt/ + bin/)
  --skip-toolchain      Skip installing Arm GNU Toolchain
  --skip-pyserial       Skip installing optional pyserial (UART flash/monitor)
  --skip-sha256         Skip SHA256 verification (for custom/repackaged archives)
  --force               Reinstall toolchain even if already installed
  -h, --help            Show this help message

Examples:
  ./scripts/setup-linux-env.sh                          # Install toolchain + check env
  ./scripts/setup-linux-env.sh --check                  # Check current machine readiness
  ./scripts/setup-linux-env.sh --offline ~/downloads    # Offline install from local dir
  ./scripts/setup-linux-env.sh --skip-pyserial          # Pure build environment only
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --check)
            MODE_CHECK=1
            shift
            ;;
        --offline)
            [[ $# -ge 2 ]] || { echo "[ERROR] --offline requires a path argument" >&2; exit 2; }
            OFFLINE_PATH="$2"
            shift 2
            ;;
        --mirror)
            [[ $# -ge 2 ]] || { echo "[ERROR] --mirror requires a URL argument" >&2; exit 2; }
            BASE_URL="${2%/}"
            shift 2
            ;;
        --prefix)
            [[ $# -ge 2 ]] || { echo "[ERROR] --prefix requires a directory argument" >&2; exit 2; }
            PREFIX="${2%/}"
            shift 2
            ;;
        --skip-toolchain)
            SKIP_TOOLCHAIN=1
            shift
            ;;
        --skip-pyserial)
            SKIP_PYSERIAL=1
            shift
            ;;
        --skip-sha256)
            SKIP_SHA256=1
            shift
            ;;
        --force)
            FORCE=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "[ERROR] Unknown option: $1" >&2
            echo "Run '$(basename "$0") --help' for usage." >&2
            exit 2
            ;;
    esac
done

OPT_DIR="${PREFIX}/opt"
BIN_DIR="${PREFIX}/bin"

info() { printf '[INFO] %s\n' "$*"; }
ok()   { printf '[ OK ] %s\n' "$*"; }
warn() { printf '[WARN] %s\n' "$*"; }
fail() { printf '[FAIL] %s\n' "$*" >&2; }

detect_arch() {
    local machine
    machine="$(uname -m)"
    case "${machine}" in
        x86_64|amd64)
            HOST_ARCH="x86_64"
            EXPECTED_SHA256="${SHA256_X86_64}"
            ;;
        aarch64|arm64)
            HOST_ARCH="aarch64"
            EXPECTED_SHA256="${SHA256_AARCH64}"
            ;;
        *)
            fail "Unsupported Linux CPU architecture: ${machine} (supported: x86_64, aarch64)"
            exit 1
            ;;
    esac
    TOOLCHAIN_DIR_NAME="arm-gnu-toolchain-${TOOLCHAIN_VER}-${HOST_ARCH}-arm-none-eabi"
    TOOLCHAIN_TARBALL="${TOOLCHAIN_DIR_NAME}.tar.xz"
    TOOLCHAIN_URL="${BASE_URL}/${TOOLCHAIN_TARBALL}"
    TOOLCHAIN_DEST="${OPT_DIR}/${TOOLCHAIN_DIR_NAME}"
}

detect_distro_hint() {
    if [[ -r /etc/os-release ]]; then
        # shellcheck disable=SC1091
        . /etc/os-release
        case "${ID:-}" in
            ubuntu|debian|linuxmint|pop)
                echo "apt"
                return
                ;;
            arch|manjaro|endeavouros)
                echo "pacman"
                return
                ;;
            fedora|rhel|centos|rocky|almalinux)
                echo "dnf"
                return
                ;;
        esac
    fi
    echo "generic"
}

resolve_arm_prefix() {
    # Mirrors tools/gcc_build/mk/toolchain.mk detection order
    if [[ -n "${CROSS_COMPILE:-}" ]]; then
        echo "${CROSS_COMPILE}"
    elif command -v arm-none-eabi-gcc >/dev/null 2>&1; then
        echo "arm-none-eabi-"
    elif [[ -x "${BIN_DIR}/arm-none-eabi-gcc" ]]; then
        echo "${BIN_DIR}/arm-none-eabi-"
    elif [[ -x "${HOME}/.local/bin/arm-none-eabi-gcc" ]]; then
        echo "${HOME}/.local/bin/arm-none-eabi-"
    else
        echo ""
    fi
}

check_make_version() {
    if ! command -v make >/dev/null 2>&1; then
        fail "GNU Make not found (requires >= 4.2)"
        return 1
    fi
    local ver major minor
    ver="$(make --version | head -n 1 | grep -Eo '[0-9]+\.[0-9]+' | head -n 1 || true)"
    major="${ver%%.*}"
    minor="${ver#*.}"
    if [[ -z "${ver}" || "${major}" -lt 4 || ( "${major}" -eq 4 && "${minor}" -lt 2 ) ]]; then
        fail "GNU Make ${ver:-unknown} found, but >= 4.2 is required (for \$(file <...) in app.mk/linker.mk)"
        return 1
    fi
    ok "GNU Make ${ver} ($(command -v make))"
    return 0
}

check_python_version() {
    if ! command -v python3 >/dev/null 2>&1; then
        fail "python3 not found (requires >= 3.7)"
        return 1
    fi
    local ver
    ver="$(python3 -c 'import sys; print(f"{sys.version_info[0]}.{sys.version_info[1]}.{sys.version_info[2]}")')"
    if ! python3 -c 'import sys; sys.exit(0 if sys.version_info >= (3, 7) else 1)'; then
        fail "Python ${ver} found, but >= 3.7 is required"
        return 1
    fi
    ok "Python ${ver} ($(command -v python3))"
    return 0
}

check_awk() {
    if ! command -v awk >/dev/null 2>&1; then
        fail "awk not found (required to generate rom_sym.ld)"
        return 1
    fi
    ok "awk ($(command -v awk))"
    return 0
}

check_arm_toolchain() {
    local prefix gcc_cmd gcc_path gcc_ver tool missing_tools=0
    prefix="$(resolve_arm_prefix)"
    if [[ -z "${prefix}" ]]; then
        fail "arm-none-eabi-gcc not found in PATH or ${BIN_DIR}"
        return 1
    fi

    gcc_cmd="${prefix}gcc"
    if ! gcc_path="$(command -v "${gcc_cmd}" 2>/dev/null)"; then
        fail "Cannot execute ${gcc_cmd}"
        return 1
    fi
    gcc_ver="$("${gcc_path}" --version | head -n 1)"
    ok "GCC: ${gcc_ver} (${gcc_path})"

    for tool in ranlib objcopy objdump readelf size; do
        if ! command -v "${prefix}${tool}" >/dev/null 2>&1; then
            fail "Missing binutils tool: ${prefix}${tool}"
            missing_tools=1
        fi
    done
    if [[ "${missing_tools}" -ne 0 ]]; then
        return 1
    fi

    # Verify newlib-nano specs & libc_nano.a (required by toolchain.mk & app.mk)
    local nano_specs nosys_specs libc_nano
    nano_specs="$("${gcc_path}" -mcpu=cortex-m0 -mthumb -print-file-name=nano.specs 2>/dev/null || true)"
    nosys_specs="$("${gcc_path}" -mcpu=cortex-m0 -mthumb -print-file-name=nosys.specs 2>/dev/null || true)"
    libc_nano="$("${gcc_path}" -mcpu=cortex-m0 -mthumb --specs=nano.specs -print-file-name=libc_nano.a 2>/dev/null || true)"

    if [[ ! -f "${nano_specs}" || ! -f "${nosys_specs}" || ! -f "${libc_nano}" ]]; then
        fail "newlib-nano incomplete (nano.specs / nosys.specs / libc_nano.a missing for Cortex-M0)"
        echo "       On Debian/Ubuntu: sudo apt-get install -y libnewlib-arm-none-eabi" >&2
        echo "       Or run: ./scripts/setup-linux-env.sh (installs self-contained Arm GNU Toolchain)" >&2
        return 1
    fi
    ok "newlib-nano ready (${libc_nano})"

    # Warn if ~/.local/bin has our pinned toolchain but system PATH shadows it
    if [[ -x "${BIN_DIR}/arm-none-eabi-gcc" && "${gcc_path}" != "${BIN_DIR}/arm-none-eabi-gcc" ]]; then
        local local_real sys_real
        local_real="$(readlink -f "${BIN_DIR}/arm-none-eabi-gcc" 2>/dev/null || echo "${BIN_DIR}/arm-none-eabi-gcc")"
        sys_real="$(readlink -f "${gcc_path}" 2>/dev/null || echo "${gcc_path}")"
        if [[ "${local_real}" != "${sys_real}" ]]; then
            warn "PATH resolves to ${gcc_path}, shadowing ${BIN_DIR}/arm-none-eabi-gcc"
            echo "       To prefer the pinned toolchain, put ${BIN_DIR} ahead in PATH or pass CROSS_COMPILE=${BIN_DIR}/arm-none-eabi-"
        fi
    fi
    return 0
}

check_optional_deps() {
    if command -v python3 >/dev/null 2>&1; then
        if python3 -c 'import serial' >/dev/null 2>&1; then
            local pyserial_ver
            pyserial_ver="$(python3 -c 'import serial; print(getattr(serial, "__version__", "unknown"))')"
            ok "pyserial ${pyserial_ver} (optional: UART flash/monitor ready)"
        else
            warn "pyserial not installed (optional; only needed for make flash/monitor/chipinfo/erase)"
            local distro
            distro="$(detect_distro_hint)"
            case "${distro}" in
                apt)    echo "       Install: sudo apt-get install -y python3-serial  (or pip install -r tools/gcc_build/requirements.txt)" ;;
                pacman) echo "       Install: sudo pacman -S python-pyserial  (or pip install -r tools/gcc_build/requirements.txt)" ;;
                dnf)    echo "       Install: sudo dnf install -y python3-pyserial  (or pip install -r tools/gcc_build/requirements.txt)" ;;
                *)      echo "       Install: pip install -r tools/gcc_build/requirements.txt" ;;
            esac
        fi
    fi

    # Check serial port group membership (informational)
    if id -Gn 2>/dev/null | grep -Eq '\b(dialout|uucp|plugdev)\b'; then
        ok "Serial port group membership detected ($(id -Gn | tr ' ' '\n' | grep -E '^(dialout|uucp|plugdev)$' | tr '\n' ' ' | sed 's/ $//'))"
    else
        warn "User '$(id -un)' is not in dialout/uucp group (needed for /dev/ttyUSB* flashing without sudo)"
        local distro
        distro="$(detect_distro_hint)"
        if [[ "${distro}" == "pacman" ]]; then
            echo "       Fix: sudo usermod -aG uucp \"\$USER\" && newgrp uucp"
        else
            echo "       Fix: sudo usermod -aG dialout \"\$USER\" && newgrp dialout"
        fi
    fi
}

run_check() {
    local errors=0
    echo "=== PB-03 Linux GCC Environment Check ==="
    check_arm_toolchain || errors=$((errors + 1))
    check_make_version  || errors=$((errors + 1))
    check_python_version || errors=$((errors + 1))
    check_awk           || errors=$((errors + 1))
    check_optional_deps

    echo "========================================="
    if [[ "${errors}" -eq 0 ]]; then
        ok "All required Linux GCC build dependencies are ready!"
        echo "   Try: make all-demos -j"
        return 0
    else
        fail "${errors} required dependency check(s) failed."
        echo "   Run './scripts/setup-linux-env.sh' to install the pinned Arm GNU Toolchain (${TOOLCHAIN_VER})," >&2
        echo "   or install missing system tools (make >= 4.2, python3 >= 3.7, awk) via your distro package manager." >&2
        return 1
    fi
}

download_file() {
    local url="$1"
    local dst="$2"
    if command -v curl >/dev/null 2>&1; then
        curl -fL --retry 3 --progress-bar "${url}" -o "${dst}"
    elif command -v wget >/dev/null 2>&1; then
        wget --tries=3 --show-progress -O "${dst}" "${url}"
    else
        fail "Neither curl nor wget is installed. Install one or use --offline <path>."
        exit 1
    fi
}

verify_sha256() {
    local file="$1"
    local expected="$2"
    if [[ "${SKIP_SHA256}" -eq 1 ]]; then
        warn "Skipping SHA256 verification (--skip-sha256)"
        return 0
    fi
    if ! command -v sha256sum >/dev/null 2>&1; then
        warn "sha256sum not found; skipping checksum verification"
        return 0
    fi
    info "Verifying SHA256 checksum..."
    local actual
    actual="$(sha256sum "${file}" | awk '{print $1}')"
    if [[ "${actual}" != "${expected}" ]]; then
        fail "SHA256 mismatch for $(basename "${file}")!"
        echo "       Expected: ${expected}" >&2
        echo "       Actual:   ${actual}" >&2
        exit 1
    fi
    ok "SHA256 verified (${actual})"
}

symlink_toolchain() {
    mkdir -p "${BIN_DIR}"
    local count=0 bin_path bin_name
    for bin_path in "${TOOLCHAIN_DEST}/bin"/arm-none-eabi-*; do
        [[ -x "${bin_path}" ]] || continue
        bin_name="$(basename "${bin_path}")"
        ln -sfn "${bin_path}" "${BIN_DIR}/${bin_name}"
        count=$((count + 1))
    done
    ok "Linked ${count} arm-none-eabi-* binaries into ${BIN_DIR}"
}

install_toolchain() {
    detect_arch

    if [[ "${FORCE}" -eq 0 && -x "${TOOLCHAIN_DEST}/bin/arm-none-eabi-gcc" ]]; then
        ok "Toolchain already installed at ${TOOLCHAIN_DEST}"
        symlink_toolchain
        return 0
    fi

    if ! command -v tar >/dev/null 2>&1; then
        fail "tar not found (required to extract toolchain archive)"
        exit 1
    fi
    if ! command -v xz >/dev/null 2>&1; then
        fail "xz not found (required to extract .tar.xz archive; install xz-utils / xz)"
        exit 1
    fi

    local archive_path=""
    TMP_DIR="$(mktemp -d)"

    if [[ -n "${OFFLINE_PATH}" ]]; then
        if [[ -f "${OFFLINE_PATH}" ]]; then
            archive_path="${OFFLINE_PATH}"
        elif [[ -d "${OFFLINE_PATH}" ]]; then
            archive_path="${OFFLINE_PATH}/${TOOLCHAIN_TARBALL}"
            if [[ ! -f "${archive_path}" ]]; then
                fail "Offline archive not found: ${archive_path}"
                exit 1
            fi
        else
            fail "Offline path does not exist: ${OFFLINE_PATH}"
            exit 1
        fi
        info "Using offline archive: ${archive_path}"
    else
        archive_path="${TMP_DIR}/${TOOLCHAIN_TARBALL}"
        info "Downloading Arm GNU Toolchain ${TOOLCHAIN_VER} (${HOST_ARCH})..."
        info "URL: ${TOOLCHAIN_URL}"
        download_file "${TOOLCHAIN_URL}" "${archive_path}"
    fi

    verify_sha256 "${archive_path}" "${EXPECTED_SHA256}"

    mkdir -p "${OPT_DIR}"
    local stage_dir="${OPT_DIR}/.${TOOLCHAIN_DIR_NAME}.tmp.$$"
    rm -rf "${stage_dir}"
    mkdir -p "${stage_dir}"

    info "Extracting to ${TOOLCHAIN_DEST} (this may take a moment)..."
    tar -xJf "${archive_path}" -C "${stage_dir}" --strip-components=1

    if [[ ! -x "${stage_dir}/bin/arm-none-eabi-gcc" ]]; then
        rm -rf "${stage_dir}"
        fail "Extracted archive does not contain bin/arm-none-eabi-gcc"
        exit 1
    fi

    rm -rf "${TOOLCHAIN_DEST}"
    mv "${stage_dir}" "${TOOLCHAIN_DEST}"
    ok "Installed Arm GNU Toolchain ${TOOLCHAIN_VER} to ${TOOLCHAIN_DEST}"

    symlink_toolchain
}

install_pyserial() {
    if ! command -v python3 >/dev/null 2>&1; then
        warn "python3 not found; skipping optional pyserial installation"
        return 0
    fi
    if python3 -c 'import serial' >/dev/null 2>&1; then
        ok "pyserial already available"
        return 0
    fi
    if [[ ! -f "${REQ_FILE}" ]]; then
        warn "Missing ${REQ_FILE}; skipping pyserial installation"
        return 0
    fi

    if [[ -n "${OFFLINE_PATH}" && -d "${OFFLINE_PATH}" ]]; then
        if ls "${OFFLINE_PATH}"/pyserial*.whl >/dev/null 2>&1 && python3 -m pip --version >/dev/null 2>&1; then
            info "Installing pyserial from offline directory ${OFFLINE_PATH}..."
            if python3 -m pip install --user --no-index --find-links "${OFFLINE_PATH}" -r "${REQ_FILE}"; then
                ok "pyserial installed from offline directory"
                return 0
            fi
        fi
        warn "Skipping pyserial in offline mode (no compatible wheel or pip blocked by PEP 668)"
        return 0
    fi

    if python3 -m pip --version >/dev/null 2>&1; then
        info "Installing optional pyserial via pip (--user)..."
        if python3 -m pip install --user -r "${REQ_FILE}" >/dev/null 2>&1; then
            ok "pyserial installed via pip (--user)"
            return 0
        else
            warn "pip install --user skipped (likely PEP 668 externally-managed Python)."
            echo "       For UART flashing/monitoring, install your distro package (e.g. 'sudo apt-get install -y python3-serial')"
            echo "       or use a venv / 'pip install --user --break-system-packages -r tools/gcc_build/requirements.txt'."
        fi
    else
        warn "pip is not installed; skipping optional pyserial (only needed for make flash/monitor)."
    fi
}

main() {
    if [[ "${MODE_CHECK}" -eq 1 ]]; then
        run_check
        exit $?
    fi

    if [[ "${SKIP_TOOLCHAIN}" -eq 0 ]]; then
        install_toolchain
    fi

    if [[ "${SKIP_PYSERIAL}" -eq 0 ]]; then
        install_pyserial
    fi

    echo ""
    run_check
}

main
