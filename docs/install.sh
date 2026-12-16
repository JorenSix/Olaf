#!/usr/bin/env bash
# Install the latest stable Olaf CLI. Compatible with macOS Bash 3.2 and Git Bash.
set -euo pipefail

install_olaf() {
    local base=https://github.com/JorenSix/Olaf/releases/latest/download
    local dir=${OLAF_INSTALL_DIR:-"$HOME/.local/bin"} os arch asset='' name=olaf status
    case "$(uname -s)" in
        Darwin) os=macos ;;
        Linux) os=linux ;;
        MINGW*|MSYS*|CYGWIN*) os=windows; name=olaf.exe ;;
        *) os=other ;;
    esac
    arch=$(uname -m)
    if [[ $os == windows ]]; then
        arch=${PROCESSOR_ARCHITEW6432:-${PROCESSOR_ARCHITECTURE:-$arch}}
    fi
    case "$arch" in
        aarch64|arm64|ARM64) arch=aarch64 ;;
        x86_64|amd64|AMD64) arch=x86_64 ;;
        *) arch=other ;;
    esac
    if [[ $os != other && $arch != other ]]; then
        asset="olaf_cli-$os-$arch.tar.gz"
        if [[ $os == windows ]]; then asset="olaf_cli-$os-$arch.zip"; fi
    fi

    mkdir -p -- "$dir"
    # Stage on the destination filesystem so replacement is a single rename.
    stage=$(mktemp -d "$dir/.olaf-install.XXXXXXXX")
    trap 'rm -rf -- "$stage"' EXIT
    mkdir "$stage/home"
    if [[ -n $asset ]]; then
        echo "Downloading $asset"
        status=$(curl --proto '=https' -sSL -o "$stage/archive" -w '%{http_code}' "$base/$asset")
        case "$status" in
            200)
                if [[ $os == windows ]]; then
                    unzip -p "$stage/archive" "$name" > "$stage/$name"
                else
                    tar -xOzf "$stage/archive" "$name" > "$stage/$name"
                fi
                test -s "$stage/$name"
                chmod 755 "$stage/$name"
                if ! HOME="$stage/home" "$stage/$name" help </dev/null >/dev/null; then
                    asset=''
                fi ;;
            404) asset='' ;;
            *) echo "Download failed (HTTP $status)" >&2; return 1 ;;
        esac
    fi
    if [[ -z $asset ]]; then
        echo "Trying the Cosmopolitan build (olaf.com)"
        curl --proto '=https' -fsSL "$base/olaf.com" -o "$stage/$name"
        chmod 755 "$stage/$name"
        if ! HOME="$stage/home" "$stage/$name" help </dev/null >/dev/null; then
            echo "Cannot run Olaf on $(uname -s) $(uname -m). Existing installation unchanged." >&2
            return 1
        fi
    fi
    test ! -d "$dir/$name"
    mv -f -- "$stage/$name" "$dir/$name"
    echo "Installed $dir/$name"
    case ":$PATH:" in
        *":$dir:"*) ;;
        *) printf 'For this shell, run: export PATH=%q:"$PATH"\n' "$dir" ;;
    esac
}
install_olaf
