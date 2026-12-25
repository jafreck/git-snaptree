#!/bin/sh
set -eu

REPO="${GIT_SNAPTREE_REPO:-jafreck/git-snaptree}"
VERSION="${GIT_SNAPTREE_VERSION:-latest}"
INSTALL_PREFIX="${PREFIX:-}"

if [ -z "$INSTALL_PREFIX" ]; then
    if [ -w /usr/local/bin ] || { [ ! -e /usr/local/bin ] && [ -w /usr/local ]; }; then
        INSTALL_PREFIX="/usr/local"
    else
        INSTALL_PREFIX="${HOME}/.local"
    fi
fi

INSTALL_DIR="${INSTALL_PREFIX}/bin"

fetch() {
    url="$1"
    dest="$2"
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL "$url" -o "$dest"
    elif command -v wget >/dev/null 2>&1; then
        wget -qO "$dest" "$url"
    else
        printf 'error: curl or wget is required\n' >&2
        exit 1
    fi
}

fetch_stdout() {
    url="$1"
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL "$url"
    elif command -v wget >/dev/null 2>&1; then
        wget -qO- "$url"
    else
        printf 'error: curl or wget is required\n' >&2
        exit 1
    fi
}

verify_sha256() {
    archive_path="$1"
    sums_path="$2"
    archive_name="$3"
    expected_line=$(awk -v f="$archive_name" '$2 == f || $2 == "*" f { print; exit }' "$sums_path")

    if [ -z "$expected_line" ]; then
        printf 'error: checksum entry not found for %s\n' "$archive_name" >&2
        exit 1
    fi

    if command -v sha256sum >/dev/null 2>&1; then
        printf '%s\n' "$expected_line" | (cd "$(dirname "$archive_path")" && sha256sum -c - >/dev/null)
    elif command -v shasum >/dev/null 2>&1; then
        printf '%s\n' "$expected_line" | (cd "$(dirname "$archive_path")" && shasum -a 256 -c - >/dev/null)
    else
        printf 'warning: neither sha256sum nor shasum found; skipping checksum verification\n' >&2
    fi
}

case "$(uname -s)" in
    Darwin) os="darwin" ;;
    Linux) os="linux" ;;
    *)
        printf 'error: unsupported OS: %s (build from source instead)\n' "$(uname -s)" >&2
        exit 1
        ;;
esac

case "$(uname -m)" in
    arm64|aarch64) arch="arm64" ;;
    x86_64|amd64) arch="amd64" ;;
    *)
        printf 'error: unsupported architecture: %s (build from source instead)\n' "$(uname -m)" >&2
        exit 1
        ;;
esac

if [ "$VERSION" = "latest" ]; then
    VERSION=$(fetch_stdout "https://api.github.com/repos/${REPO}/releases/latest" \
        | sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' \
        | head -n 1)
    if [ -z "$VERSION" ]; then
        printf 'error: could not determine latest release for %s\n' "$REPO" >&2
        exit 1
    fi
fi

archive="git-snaptree-${VERSION}-${os}-${arch}.tar.gz"
base_url="https://github.com/${REPO}/releases/download/${VERSION}"

tmpdir=$(mktemp -d)
cleanup() {
    rm -rf "$tmpdir"
}
trap cleanup EXIT INT TERM

printf 'Downloading %s...\n' "$archive"
fetch "${base_url}/${archive}" "${tmpdir}/${archive}"
fetch "${base_url}/SHA256SUMS" "${tmpdir}/SHA256SUMS"

verify_sha256 "${tmpdir}/${archive}" "${tmpdir}/SHA256SUMS" "$archive"

tar -xzf "${tmpdir}/${archive}" -C "$tmpdir"
mkdir -p "$INSTALL_DIR"
install -m 755 "${tmpdir}/git-snaptree" "${INSTALL_DIR}/git-snaptree"
if [ -f "${tmpdir}/git-snaptree.1" ]; then
    MAN1_DIR="${INSTALL_PREFIX}/share/man/man1"
    mkdir -p "$MAN1_DIR"
    install -m 644 "${tmpdir}/git-snaptree.1" "${MAN1_DIR}/git-snaptree.1"
fi

printf 'Installed %s/git-snaptree (%s)\n' "$INSTALL_DIR" "$VERSION"
case ":$PATH:" in
    *":$INSTALL_DIR:"*) ;;
    *)
        printf '\nNote: %s is not on your PATH. Add it with:\n' "$INSTALL_DIR"
        printf '  export PATH="%s:$PATH"\n' "$INSTALL_DIR"
        ;;
esac
