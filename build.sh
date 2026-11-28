#!/usr/bin/env bash
#
# build.sh - Bootstrap build for Linux (D-002).
#
# Builds the project without make/CMake. Once the IDE exists it builds itself
# from its own project file; this script remains the bootstrap for a fresh
# machine and the CI entry point.
#
# Usage: ./build.sh [options] [command]
#   commands:  build (default) | test | clean
#   options:   --config=debug|release   (default: debug)
#              --cc=gcc|clang           (default: gcc)
#              --sanitize               AddressSanitizer + UBSan (debug only)
#              --jobs=N                 parallel compile jobs (default: all cores)
#              --verbose                print every command
#              --stamp=dev|release      dev (default): the versions carry the
#                                       commit ("0.1.0-dev+fcd4ed5"); release:
#                                       bare (scripts/release.sh's)
#
# Output: build/<cc>-<config>[-san]/{obj,lib,bin}
# Compilation is incremental: an object is rebuilt when its source or any
# header it includes (from the compiler's .d file) is newer, or when the
# compile flags change.

set -euo pipefail
cd "$(dirname "$0")"

CONFIG=debug
CC_NAME=gcc
SANITIZE=0
JOBS=$(nproc)
VERBOSE=0
COMMAND=build
STAMP=dev

for arg in "$@"; do
    case "$arg" in
        --config=*)  CONFIG="${arg#*=}" ;;
        --cc=*)      CC_NAME="${arg#*=}" ;;
        --sanitize)  SANITIZE=1 ;;
        --jobs=*)    JOBS="${arg#*=}" ;;
        --verbose)   VERBOSE=1 ;;
        --stamp=*)   STAMP="${arg#*=}" ;;
        build|test|clean) COMMAND="$arg" ;;
        -h|--help)   sed -n '3,20p' "$0"; exit 0 ;;
        *) echo "build.sh: unknown argument '$arg'" >&2; exit 2 ;;
    esac
done

case "$CC_NAME" in gcc|clang) ;; *) echo "build.sh: --cc must be gcc or clang" >&2; exit 2 ;; esac
case "$CONFIG" in debug|release) ;; *) echo "build.sh: --config must be debug or release" >&2; exit 2 ;; esac
case "$STAMP" in dev|release) ;; *) echo "build.sh: --stamp must be dev or release" >&2; exit 2 ;; esac

# ---- Toolchain flags -------------------------------------------------------

CC="$CC_NAME"
case "$CC_NAME" in gcc) CXX=g++ ;; clang) CXX=clang++ ;; esac
# -Wno-missing-field-initializers: the tables leave their trailing fields zero by
# design; current GCC and clang do not warn of that, GCC 8 (the release's, D-074) does.
WARNINGS="-Wall -Wextra -Wpedantic -Wshadow -Wpointer-arith -Wcast-align -Werror \
-Wno-missing-field-initializers"
CFLAGS_COMMON="-std=c99 $WARNINGS -Wstrict-prototypes -Wmissing-prototypes -Isrc -Iapps -Itests -Itests/framework"
# C++ is the UI subset (D-017, 03 §1): no exceptions, RTTI or thread-safe
# statics, and the program does not link libstdc++ (we link with the C driver).
# -Wno-variadic-macros: the shared C99 headers use variadic macros, which every
# supported compiler accepts in C++ too (12 §1).
CXXFLAGS_COMMON="-std=c++98 $WARNINGS -Wno-variadic-macros -Wnon-virtual-dtor \
-Woverloaded-virtual -fno-exceptions -fno-rtti -fno-threadsafe-statics -Isrc -Iapps -Itests -Itests/framework"
case "$CONFIG" in
    debug)   CFLAGS_CONFIG="-O0 -g3" ;;
    release) CFLAGS_CONFIG="-O2 -DNDEBUG" ;;   # no debug info: that is the debug config
esac
LDFLAGS=""
SUFFIX=""
if [[ $SANITIZE == 1 ]]; then
    CFLAGS_CONFIG="$CFLAGS_CONFIG -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all"
    LDFLAGS="-fsanitize=address,undefined"
    SUFFIX="-san"
fi
OUT="build/${CC_NAME}-${CONFIG}${SUFFIX}"
OBJ="$OUT/obj"
LIB="$OUT/lib"
BIN="$OUT/bin"
GEN="$OUT/gen"   # generated headers (app_versions.h)

CFLAGS="$CFLAGS_COMMON $CFLAGS_CONFIG -I$GEN"
CXXFLAGS="$CXXFLAGS_COMMON $CFLAGS_CONFIG -I$GEN"

# ---- Project definition ----------------------------------------------------
# build.def (shared with build.bat) lists the libraries, executables, tests and
# data; words prefixed "windows:" are left out here, "linux:" ones kept bare.

declare -A LIBRARIES=() EXECUTABLES=() SYSTEM_LIBS=() DATA=()
LIBRARY_ORDER=() EXECUTABLE_ORDER=() TESTS=() DATA_ORDER=()

host_words() {   # words... -> those for this host, prefix removed
    local w
    for w in "$@"; do
        case "$w" in
            linux:*)   printf '%s ' "${w#linux:}" ;;
            windows:*) ;;
            *)         printf '%s ' "$w" ;;
        esac
    done
}

read_project() {
    local kind name rest line=0 words
    while read -r kind name rest; do
        line=$((line + 1))
        [[ -z $kind || $kind == \#* ]] && continue
        words=$(host_words $rest)
        case "$kind" in
            lib)
                [[ -v LIBRARIES[$name] ]] || LIBRARY_ORDER+=("$name")
                LIBRARIES[$name]="${LIBRARIES[$name]:-}$words" ;;
            exe)
                EXECUTABLE_ORDER+=("$name")
                EXECUTABLES[$name]="$words" ;;
            system)
                SYSTEM_LIBS[$name]="${SYSTEM_LIBS[$name]:-}$words" ;;
            test)
                TESTS+=("$name" $words) ;;
            windowed) ;;   # only Windows links them apart (build.bat)
            icon) ;;       # an executable's icon: only Windows has them (build.bat)
            data)
                DATA_ORDER+=("$name")
                DATA[$name]="$words" ;;
            *) echo "build.def:$line: unknown entry '$kind'" >&2; exit 2 ;;
        esac
    done < build.def
}
read_project

# The clean source of a release has no tests/ (D-074): then only what is built
# from the other directories, the programs.
if [[ ! -d tests ]]; then
    only_programs() {   # names... -> those whose sources are not under tests/
        local name spec
        for name in "$@"; do
            spec=${LIBRARIES[$name]:-${EXECUTABLES[$name]:-}}
            [[ $spec == *tests/* ]] || printf '%s\n' "$name"
        done
    }
    mapfile -t LIBRARY_ORDER < <(only_programs "${LIBRARY_ORDER[@]}")
    mapfile -t EXECUTABLE_ORDER < <(only_programs "${EXECUTABLE_ORDER[@]}")
    TESTS=()
fi

# ---- Helpers ---------------------------------------------------------------

log()  { printf '%s\n' "$*"; }
run()  { [[ $VERBOSE == 1 ]] && log "$*"; "$@"; }

sources_of() {   # dirs... -> sorted *.c / *.cpp files
    local d
    for d in "$@"; do
        find "$d" -maxdepth 1 \( -name '*.c' -o -name '*.cpp' \) | sort
    done
}

obj_of() { printf '%s/%s.o' "$OBJ" "${1%.*}"; }

# Compiler and flags for a source file, by extension.
compiler_of() { [[ $1 == *.cpp ]] && printf '%s' "$CXX" || printf '%s' "$CC"; }
flags_of()    { [[ $1 == *.cpp ]] && printf '%s' "$CXXFLAGS" || printf '%s' "$CFLAGS"; }

# True if the object is missing or older than any of its dependencies.
needs_rebuild() {
    local src=$1 obj=$2 dep="${2%.o}.d" flags="${2%.o}.flags" f
    [[ -f $obj && -f $dep && -f $flags ]] || return 0
    [[ "$(cat "$flags")" == "$(flags_of "$src")" ]] || return 0
    [[ $src -nt $obj ]] && return 0
    # .d format: "obj: dep1 dep2 \ <newline> dep3 ..."
    for f in $(sed -e 's/^[^:]*://' -e 's/\\$//' "$dep"); do
        [[ ! -e $f || $f -nt $obj ]] && return 0
    done
    return 1
}

compile_one() {
    local src=$1 obj=$2 cc flags
    cc=$(compiler_of "$src")
    flags=$(flags_of "$src")
    mkdir -p "$(dirname "$obj")"
    [[ $VERBOSE == 1 ]] && log "$cc $flags -MMD -MP -c $src -o $obj"
    if $cc $flags -MMD -MP -MF "${obj%.o}.d" -c "$src" -o "$obj"; then
        printf '%s' "$flags" > "${obj%.o}.flags"
    else
        rm -f "$obj"
        return 1
    fi
}

# Compiles the given sources in parallel; fails if any compile fails.
compile_all() {
    local src obj failed=0 pending=()
    for src in "$@"; do
        obj=$(obj_of "$src")
        needs_rebuild "$src" "$obj" && pending+=("$src")
    done
    (( ${#pending[@]} == 0 )) && return 0
    log "  compiling ${#pending[@]} file(s)"
    for src in "${pending[@]}"; do
        while (( $(jobs -rp | wc -l) >= JOBS )); do
            wait -n || failed=1
        done
        compile_one "$src" "$(obj_of "$src")" &
    done
    while (( $(jobs -rp | wc -l) > 0 )); do
        wait -n || failed=1
    done
    return $failed
}

build_library() {
    local name=$1 srcs objs=() src out="$LIB/lib$1.a"
    mapfile -t srcs < <(sources_of ${LIBRARIES[$name]})
    log "lib $name"
    compile_all "${srcs[@]}"
    for src in "${srcs[@]}"; do objs+=("$(obj_of "$src")"); done
    mkdir -p "$LIB"
    if [[ ! -f $out ]] || [[ -n $(find "${objs[@]}" -newer "$out" 2>/dev/null | head -1) ]]; then
        rm -f "$out"
        run ar rcs "$out" "${objs[@]}"
    fi
}

build_executable() {
    local name=$1 spec dirs libs groups group syslibs="" srcs objs=() src lib libfiles=() out="$BIN/$1"
    spec=${EXECUTABLES[$name]}
    IFS='|' read -r dirs libs groups <<< "$spec"
    for group in $groups; do syslibs="$syslibs ${SYSTEM_LIBS[$group]:-}"; done
    mapfile -t srcs < <(sources_of $dirs)
    log "bin $name"
    compile_all "${srcs[@]}"
    for src in "${srcs[@]}"; do objs+=("$(obj_of "$src")"); done
    for lib in $libs; do libfiles+=("$LIB/lib$lib.a"); done
    mkdir -p "$BIN"
    if [[ ! -f $out ]] || [[ -n $(find "${objs[@]}" "${libfiles[@]}" -newer "$out" 2>/dev/null | head -1) ]]; then
        run $CC $LDFLAGS -o "$out" "${objs[@]}" "${libfiles[@]}" $syslibs
    fi
}

# build.def's data, copied beside the programs (D-029); a missing one stops the build, but
# one ending in '?', skipped.
stage_data() {
    local entry src dst
    for entry in "${DATA_ORDER[@]}"; do
        src=${entry%\?}
        dst="$BIN/data/${DATA[$entry]% }"
        if [[ ! -e $src && $src == "$entry" ]]; then
            echo "build.sh: $src is missing (build.def's data)" >&2
            exit 1
        fi
        if [[ -d $src ]]; then
            mkdir -p "$dst"
            run cp -R -u "$src/." "$dst/"
        elif [[ -f $src ]]; then
            mkdir -p "$(dirname "$dst")"
            run cp -u "$src" "$dst"
        fi
    done
}

# app_versions.h from VERSION (D-074): APP_VERSION_<PROGRAM> for each line
# "program version"; a dev stamp appends the commit when there is git. Written
# only when it changes, so the build stays incremental.
generate_versions() {
    local out="$GEN/app_versions.h" tmp program version suffix=""
    if [[ $STAMP == dev ]]; then
        suffix="-dev"
        local commit
        commit=$(git rev-parse --short HEAD 2>/dev/null || true)
        [[ -n $commit ]] && suffix="$suffix+$commit"
    fi
    mkdir -p "$GEN"
    tmp=$(mktemp -p "$GEN")
    {
        printf '/* Generated by build.sh from VERSION: do not edit. */\n'
        while read -r program version; do
            [[ -z $program ]] && continue
            printf '#define APP_VERSION_%s "%s%s"\n' "${program^^}" "$version" "$suffix"
        done < VERSION
    } > "$tmp"
    if cmp -s "$tmp" "$out"; then rm -f "$tmp"; else mv "$tmp" "$out"; fi
}

build_all() {
    local name
    generate_versions
    for name in "${LIBRARY_ORDER[@]}"; do build_library "$name"; done
    for name in "${EXECUTABLE_ORDER[@]}"; do build_executable "$name"; done
    stage_data
}

# Style check (12 §3): no source line longer than 100 columns, no tabs. Columns are
# characters whatever the user's locale (a box-drawing one is one column).
check_style() {
    local bad
    bad=$(find src apps $([[ -d tests ]] && echo tests) -name '*.[ch]' -o -name '*.cpp' | sort |
          LC_ALL=C.UTF-8 xargs awk 'length > 100 { print FILENAME ":" FNR ": line longer than 100 columns" }
                     /\t/       { print FILENAME ":" FNR ": tab character" }')
    if [[ -n $bad ]]; then
        printf '%s\n' "$bad" >&2
        return 1
    fi
}

run_tests() {
    local name failed=0
    for name in "${TESTS[@]}"; do
        log "== $name"
        if ! "$BIN/$name"; then
            failed=1
        fi
    done
    return $failed
}

# ---- Main ------------------------------------------------------------------

case "$COMMAND" in
    clean) rm -rf "$OUT"; log "removed $OUT" ;;
    build) check_style; build_all ;;
    test)  [[ -d tests ]] || { echo "build.sh: no tests/ here" >&2; exit 2; }
           check_style; build_all; run_tests ;;
esac
