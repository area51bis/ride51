#!/usr/bin/env bash
#
# package.sh - Builds the programs of RIDE51 from this source tree and makes the
# package of one system (D-074, D-082).
#
# Usage: scripts/package.sh linux|windows OUT
#
# Run from a clean source tree (the public repository's, or release.sh's
# build/release/), by the release workflow (.github/workflows/release.yml) on
# each system's runner, and by release.sh --draft here. In order:
#   1. the programs built here (build/), release configuration, bare versions:
#      linux in a container of AlmaLinux 8 (podman or docker), so they need
#      glibc 2.28 at most; windows with build.bat (MSVC);
#   2. each program's --version, and on Linux the newest glibc it needs;
#   3. OUT/ride51-<version>/: the programs, data/ (the ROMs too, from the
#      source's data/zx), examples/, manual/ and the files below;
#   4. the archive (linux: .tar.xz; windows: .zip) and its .sha256, their names
#      written to OUT/assets, one per line.
# The tests are not run (D-074: they are passed while working).
#
# Needs: linux: podman or docker, objdump, xz, sha256sum, libX11/libXext (to run
# --version); windows: Git's bash, Visual Studio's Build Tools.

set -euo pipefail

# Beside the programs, with data/, examples/ and manual/; a trailing '?': optional.
PACKAGE_FILES=(LICENSE THIRD-PARTY.md README.md CHANGELOG.md?)
GLIBC_MAX=2.28
CONTAINERFILE='FROM docker.io/library/almalinux:8
RUN dnf -y -q install gcc gcc-c++ binutils diffutils findutils libX11-devel libXext-devel \
    && dnf clean all'

fail() { printf 'package.sh: %s\n' "$*" >&2; exit 1; }
log()  { printf '== %s\n' "$*"; }

[[ $# == 2 ]] || { sed -n '6p' "$0" | sed 's/^# //' >&2; exit 2; }
HOST=$1
mkdir -p "$2"
OUT=$(cd "$2" && pwd)    # as given, before going to the source tree
cd "$(dirname "$0")/.."

mapfile -t PROGRAMS < <(awk 'NF == 2 { print $1 }' VERSION)
version_of() { awk -v p="$1" '$1 == p { print $2 }' VERSION; }
VERSION=$(version_of ride51)
[[ $VERSION =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || fail "VERSION: ride51's '$VERSION' is not x.y.z"
NAME="ride51-$VERSION"

# ---- 1. The programs ---------------------------------------------------------

# Each system's build: sets BIN (the programs' folder), EXE (their suffix) and
# ARCHIVE.
build_linux() {
    local engine image
    engine=$(command -v podman || command -v docker) || fail "podman or docker is needed"
    image="localhost/ride51-release-el8:$(printf '%s' "$CONTAINERFILE" | sha256sum | cut -c1-12)"
    if ! "$engine" image inspect "$image" > /dev/null 2>&1; then
        log "the container image $image"
        mkdir -p build/context
        printf '%s\n' "$CONTAINERFILE" | "$engine" build -q -t "$image" -f - build/context > /dev/null
    fi
    log "building in AlmaLinux 8"
    mkdir -p build
    "$engine" run --rm -v "$PWD:/src:Z" -w /src "$image" bash -c \
        "./build.sh --config=release --stamp=release build > build/build.log 2>&1 &&
         strip ${PROGRAMS[*]/#/build/gcc-release/bin/}" ||
        { tail -n 40 build/build.log >&2; fail "the build failed: build/build.log"; }
    BIN=build/gcc-release/bin
    EXE=""
    ARCHIVE="$NAME-linux-x64.tar.xz"
}

build_windows() {
    log "building with MSVC"
    mkdir -p build
    MSYS_NO_PATHCONV=1 cmd /c build.bat --config=release --stamp=release build > build/build.log 2>&1 ||
        { tail -n 40 build/build.log >&2; fail "the build failed: build/build.log"; }
    BIN=build/msvc-release/bin
    EXE=.exe
    ARCHIVE="$NAME-windows-x64.zip"
}

case "$HOST" in
    linux)   build_linux ;;
    windows) build_windows ;;
    *)       fail "unknown system '$HOST' (linux or windows)" ;;
esac

# ---- 2. Checks ---------------------------------------------------------------

for program in "${PROGRAMS[@]}"; do
    if [[ $HOST == linux ]]; then
        newest=$(objdump -T "$BIN/$program" | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' |
                 sort -uV | tail -1)
        [[ $(printf '%s\n%s\n' "$newest" "$GLIBC_MAX" | sort -V | tail -1) == "$GLIBC_MAX" ]] ||
            fail "$program needs glibc $newest (at most $GLIBC_MAX)"
    fi
    expected="$program $(version_of "$program") (RIDE51 $VERSION)"
    [[ $program == ride51 ]] && expected="RIDE51 $VERSION"
    answer=$("$BIN/$program$EXE" --version | tr -d '\r')
    [[ $answer == "$expected" ]] || fail "$program --version is '$answer', not '$expected'"
done

# ---- 3. The package ----------------------------------------------------------

log "the package"
PKG="$OUT/$NAME"
rm -rf "$PKG"
mkdir -p "$PKG"
for program in "${PROGRAMS[@]}"; do cp "$BIN/$program$EXE" "$PKG/"; done
cp -R "$BIN/data" examples manual "$PKG/"
for f in "${PACKAGE_FILES[@]}"; do
    if [[ -f ${f%\?} ]]; then cp "${f%\?}" "$PKG/"
    elif [[ $f != *\? ]]; then fail "$f is missing"; fi
done

# ---- 4. The archive ----------------------------------------------------------

rm -f "$OUT/$ARCHIVE" "$OUT/$ARCHIVE.sha256"
if [[ $HOST == linux ]]; then
    tar -C "$OUT" -cJf "$OUT/$ARCHIVE" "$NAME"
else
    # Windows' own tar makes the zip (by its name): standard '/' paths.
    "$(cygpath -u "$SYSTEMROOT")/System32/tar.exe" -a -c -f "$(cygpath -w "$OUT/$ARCHIVE")" \
        -C "$(cygpath -w "$OUT")" "$NAME"
fi
(cd "$OUT" && sha256sum "$ARCHIVE" > "$ARCHIVE.sha256")
printf '%s\n' "$OUT/$ARCHIVE" "$OUT/$ARCHIVE.sha256" > "$OUT/assets"
log "$OUT/$ARCHIVE ($(du -h "$OUT/$ARCHIVE" | cut -f1))"
