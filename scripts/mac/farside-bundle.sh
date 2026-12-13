#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Makes a Farside executable self-contained: every library it loads that is not part of macOS (Qt, FreeRDP, KDE
# frameworks, OpenSSL, their own dependencies, libKRdp) is copied into one folder, all references are rewritten to
# @rpath/<name> inside that folder, the executable gets one rpath, and nothing is left that points at Homebrew,
# /usr/local, a build tree or a home folder. The root-run processes (the broker and the login-window worker) must
# never load code from a folder a normal user can write, so the signed build is complete before it is copied to
# /Library/Application Support/Farside/bin (Task 10, Amendment 1).
#
# Usage: farside-bundle.sh --dest <folder named Frameworks> --rpath <rpath for the executables> \
#            [--identity <codesign identity> [--keychain <keychain>]] <executable>...
#   Runs as part of the build (a POST_BUILD step of the two targets, before the final signature), so the nested
#   code is signed first (inside-out). Without --identity nothing is signed here (the caller must sign).
#   The destination folder is rebuilt from scratch at every run.
# Needs the macOS tools otool, install_name_tool and codesign; bash 3.2 compatible.
set -euo pipefail

die() { echo "farside-bundle: $*" >&2; exit 1; }

DEST=""; ROOT_RPATH=""; IDENT=""; KEYCHAIN=""
ROOTS=()
while [ $# -gt 0 ]; do
    case "$1" in
        --dest) DEST=${2:?}; shift 2 ;;
        --rpath) ROOT_RPATH=${2:?}; shift 2 ;;
        --identity) IDENT=${2:?}; shift 2 ;;
        --keychain) KEYCHAIN=${2:?}; shift 2 ;;
        -*) die "unknown option $1" ;;
        *) ROOTS+=("$1"); shift ;;
    esac
done
[ -n "$DEST" ] && [ -n "$ROOT_RPATH" ] && [ ${#ROOTS[@]} -gt 0 ] || die "usage: --dest <Frameworks folder> --rpath <rpath> [--identity ID] <executable>..."
[ "$(basename "$DEST")" = Frameworks ] || die "the destination folder must be named Frameworks (it is rebuilt, so the name guards the delete): $DEST"
case "$DEST" in /*) ;; *) die "the destination must be an absolute path: $DEST" ;; esac
for f in "${ROOTS[@]}"; do [ -f "$f" ] || die "no executable at $f"; done

rpaths_of() {   # the LC_RPATH entries of a Mach-O file, one per line
    otool -l "$1" | awk '/cmd LC_RPATH/ {r=1; next} r && /^ *path / {sub(/^ *path /, ""); sub(/ \(offset [0-9]+\)$/, ""); print; r=0}'
}
refs_of() {     # the libraries a Mach-O file names, one per line, without its own id (otool -L lists it first)
    local id
    id=$(otool -D "$1" 2>/dev/null | sed -n 2p)
    otool -L "$1" | tail -n +2 | sed -e 's/^[[:space:]]*//' -e 's/ (compatibility version.*$//' | { grep -vxF -- "${id:-/nonexistent-id}" || true; }
}
expand() {      # <token path> <loader folder> <executable folder>
    case "$1" in
        @loader_path*) printf '%s' "$2${1#@loader_path}" ;;
        @executable_path*) printf '%s' "$3${1#@executable_path}" ;;
        *) printf '%s' "$1" ;;
    esac
}
# Prints the real path a reference loads, or nothing for a macOS system library.
resolve_ref() { # <reference> <the file that holds it (original location)> <executable folder>
    local ref=$1 src=$2 exedir=$3 ldir rp cand
    ldir=$(dirname "$src")
    case "$ref" in
        /usr/lib/*|/System/*) return 0 ;;
        @rpath/*)
            while IFS= read -r rp; do
                cand="$(expand "$rp" "$ldir" "$exedir")/${ref#@rpath/}"
                if [ -e "$cand" ]; then realpath "$cand"; return 0; fi
            done <<EOF
$(rpaths_of "$src")
EOF
            echo "farside-bundle: cannot resolve $ref named by $src" >&2; return 1 ;;
        @loader_path/*|@executable_path/*)
            cand=$(expand "$ref" "$ldir" "$exedir")
            [ -e "$cand" ] || { echo "farside-bundle: $ref named by $src does not exist ($cand)" >&2; return 1; }
            realpath "$cand" ;;
        /*)
            [ -e "$ref" ] || { echo "farside-bundle: $ref named by $src does not exist" >&2; return 1; }
            realpath "$ref" ;;
        *) echo "farside-bundle: relative reference $ref in $src" >&2; return 1 ;;
    esac
}

# Proof: nothing but system libraries and @rpath names is left in a file (no absolute path, no foreign rpath).
bad=0
check_file() {
    local ref rp
    while IFS= read -r ref; do
        case "$ref" in ""|/usr/lib/*|/System/*|@rpath/*) ;; *) echo "farside-bundle: $1 still names $ref" >&2; bad=1 ;; esac
    done <<EOF
$(refs_of "$1")
EOF
    while IFS= read -r rp; do
        case "$rp" in ""|@loader_path*|@executable_path*) ;; *) echo "farside-bundle: $1 still has the rpath $rp" >&2; bad=1 ;; esac
    done <<EOF
$(rpaths_of "$1")
EOF
}

is_macho() { otool -L "$1" >/dev/null 2>&1; }

# The destination folder of an already bundled executable must be complete and, when this run signs, signed: every Mach-O file in it is
# self-contained, every @rpath library any of them names is in the folder, every library and framework verifies. A half-finished earlier
# run (killed after the executables were rewritten, a failed codesign) is therefore never accepted; it fails here with the reason.
verify_tree() {
    local f ref top why=0
    [ -d "$DEST" ] || { echo "farside-bundle: $DEST does not exist" >&2; why=1; }
    if [ "$why" = 0 ]; then
        while IFS= read -r f; do
            [ -n "$f" ] || continue
            is_macho "$f" || continue
            check_file "$f"
            while IFS= read -r ref; do
                case "$ref" in
                    @rpath/*) [ -e "$DEST/${ref#@rpath/}" ] || { echo "farside-bundle: $f needs $ref and $DEST does not hold it" >&2; why=1; } ;;
                esac
            done <<EOF2
$(refs_of "$f")
EOF2
        done <<EOF2
$(for f in "${ROOTS[@]}"; do echo "$f"; done; find "$DEST" -type f)
EOF2
    fi
    if [ "$why" = 0 ] && [ -n "$IDENT" ]; then
        while IFS= read -r top; do
            [ -n "$top" ] || continue
            codesign --verify --deep --strict "$top" >/dev/null 2>&1 || { echo "farside-bundle: $top is not validly signed" >&2; why=1; }
        done <<EOF2
$(find "$DEST" -maxdepth 1 \( -name '*.framework' -o -name '*.dylib' \))
EOF2
    fi
    [ "$why" = 0 ] && [ "$bad" = 0 ] || die "$DEST is incomplete or unsigned (see above) and the executable is already rewritten, so it cannot be rebuilt from here: relink the executable and run this step again"
}

# Idempotent: an executable that is already bundled (every library a system one or @rpath, only the bundle rpath) is not rewritten again.
# The step still verifies the destination folder in full (verify_tree): running it again without a fresh link is a no-op when the folder
# is whole, and a loud failure when it is not.
already=1
for f in "${ROOTS[@]}"; do
    while IFS= read -r ref; do
        case "$ref" in ""|/usr/lib/*|/System/*|@rpath/*) ;; *) already=0 ;; esac
    done <<EOF
$(refs_of "$f")
EOF
    [ "$(rpaths_of "$f")" = "$ROOT_RPATH" ] || already=0
done
if [ "$already" = 1 ]; then
    verify_tree
    echo "farside-bundle: already bundled, nothing to do ($DEST)"
    exit 0
fi

SRC=(); REL=(); FWROOT=()
index_of_rel() { local i; for ((i = 0; i < ${#REL[@]}; i++)); do [ "${REL[$i]}" = "$1" ] && { echo "$i"; return 0; }; done; echo -1; }
index_of_src() { local i; for ((i = 0; i < ${#SRC[@]}; i++)); do [ "${SRC[$i]}" = "$1" ] && { echo "$i"; return 0; }; done; echo -1; }
rel_of_real() { # the name a library gets inside the destination
    case "$1" in
        */*.framework/Versions/*/*) local fw=${1%/Versions/*}; echo "$(basename "$fw")/${1#"$fw"/}" ;;
        *) basename "$1" ;;
    esac
}
add_target() {  # <real path>
    local real=$1 rel idx fw=""
    rel=$(rel_of_real "$real")
    case "$real" in */*.framework/Versions/*/*) fw=${real%/Versions/*} ;; esac
    idx=$(index_of_rel "$rel")
    if [ "$idx" -ge 0 ]; then
        [ "${SRC[$idx]}" = "$real" ] || die "two different libraries would both be bundled as $rel: ${SRC[$idx]} and $real"
        return 0
    fi
    SRC+=("$real"); REL+=("$rel"); FWROOT+=("$fw")
}

EXEDIR=$(dirname "$(realpath "${ROOTS[0]}")")
for f in "${ROOTS[@]}"; do
    real=$(realpath "$f")
    while IFS= read -r ref; do
        [ -n "$ref" ] || continue
        got=$(resolve_ref "$ref" "$real" "$(dirname "$real")") || exit 1
        [ -z "$got" ] || add_target "$got"
    done <<EOF
$(refs_of "$real")
EOF
done
i=0
while [ "$i" -lt "${#SRC[@]}" ]; do
    while IFS= read -r ref; do
        [ -n "$ref" ] || continue
        got=$(resolve_ref "$ref" "${SRC[$i]}" "$EXEDIR") || exit 1
        [ -z "$got" ] || add_target "$got"
    done <<EOF
$(refs_of "${SRC[$i]}")
EOF
    i=$((i + 1))
done

# Rebuild the destination.
mkdir -p "$(dirname "$DEST")"
rm -rf -- "${DEST:?}"
mkdir -p "$DEST"
for ((i = 0; i < ${#SRC[@]}; i++)); do
    if [ -n "${FWROOT[$i]}" ]; then
        fwname=$(basename "${FWROOT[$i]}")
        if [ ! -e "$DEST/$fwname" ]; then
            cp -R "${FWROOT[$i]}" "$DEST/$fwname"
            find "$DEST/$fwname" -name Headers -prune -exec rm -rf -- {} +
            chmod -R u+w "$DEST/$fwname"
        fi
    else
        cp "${SRC[$i]}" "$DEST/${REL[$i]}"
        chmod u+w "$DEST/${REL[$i]}"
    fi
done

# Rewrite one Mach-O file: <copy> <original (resolution context)> <executable folder> <own id or empty> <rpath to add>
rewrite() {
    local dst=$1 orig=$2 exedir=$3 id=$4 newrpath=$5 ref got j rp err
    local args=()
    [ -z "$id" ] || args+=(-id "@rpath/$id")
    while IFS= read -r ref; do
        [ -n "$ref" ] || continue
        got=$(resolve_ref "$ref" "$orig" "$exedir") || exit 1
        [ -n "$got" ] || continue
        j=$(index_of_src "$got")
        [ "$j" -ge 0 ] || die "internal: $got (named by $orig) was not collected"
        args+=(-change "$ref" "@rpath/${REL[$j]}")
    done <<EOF
$(refs_of "$orig")
EOF
    if [ ${#args[@]} -gt 0 ]; then err=$(install_name_tool "${args[@]}" "$dst" 2>&1) || die "install_name_tool failed on $dst: $err"; fi
    while IFS= read -r rp; do
        [ -n "$rp" ] || continue
        err=$(install_name_tool -delete_rpath "$rp" "$dst" 2>&1) || die "cannot remove the rpath $rp from $dst: $err"
    done <<EOF
$(rpaths_of "$orig")
EOF
    err=$(install_name_tool -add_rpath "$newrpath" "$dst" 2>&1) || die "cannot add the rpath $newrpath to $dst: $err"
}

for f in "${ROOTS[@]}"; do
    rewrite "$f" "$(realpath "$f")" "$(dirname "$(realpath "$f")")" "" "$ROOT_RPATH"
done
for ((i = 0; i < ${#SRC[@]}; i++)); do
    depth=$(printf '%s' "${REL[$i]}" | awk -F/ '{print NF - 1}')
    up="@loader_path"
    for ((d = 0; d < depth; d++)); do up="$up/.."; done
    rewrite "$DEST/${REL[$i]}" "${SRC[$i]}" "$EXEDIR" "${REL[$i]}" "$up"
done

# Sign inside-out: every dylib, then every framework folder. The caller signs the executables (and the app) last.
if [ -n "$IDENT" ]; then
    err=""
    sign=(codesign --force --sign "$IDENT")
    [ -z "$KEYCHAIN" ] || sign+=(--keychain "$KEYCHAIN")
    done_fw=""
    for ((i = 0; i < ${#SRC[@]}; i++)); do
        [ -z "${FWROOT[$i]}" ] || continue
        err=$("${sign[@]}" "$DEST/${REL[$i]}" 2>&1) || die "cannot sign $DEST/${REL[$i]}: $err"
    done
    for ((i = 0; i < ${#SRC[@]}; i++)); do
        [ -n "${FWROOT[$i]}" ] || continue
        fwname=$(basename "${FWROOT[$i]}")
        case " $done_fw " in *" $fwname "*) continue ;; esac
        # Any other Mach-O file inside the framework (helpers, plug-ins) first, with the same identity: library validation looks at
        # every one of them. The framework's own binary is signed with the framework folder below.
        while IFS= read -r nested; do
            [ -n "$nested" ] || continue
            [ "$(basename "$nested")" != "${fwname%.framework}" ] || continue
            is_macho "$nested" || continue
            err=$("${sign[@]}" "$nested" 2>&1) || die "cannot sign $nested: $err"
        done <<EOF
$(find "$DEST/$fwname" -type f)
EOF
        err=$("${sign[@]}" "$DEST/$fwname" 2>&1) || die "cannot sign $DEST/$fwname: $err"
        done_fw="$done_fw $fwname"
    done
fi

for f in "${ROOTS[@]}"; do check_file "$f"; done
for ((i = 0; i < ${#SRC[@]}; i++)); do check_file "$DEST/${REL[$i]}"; done
[ "$bad" = 0 ] || die "the result is not self-contained"
echo "farside-bundle: ${#SRC[@]} libraries in $DEST ($(du -sh "$DEST" | awk '{print $1}'))"
