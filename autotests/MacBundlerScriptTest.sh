#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# farside-bundle.sh with fake otool, install_name_tool and codesign on PATH (they work on a data folder, so this runs on any host):
#  - the first run copies the libraries and rewrites the references, signs inside-out (libraries, then the Mach-O files inside a
#    framework, then the framework folder),
#  - a second run on the finished tree is a no-op, but it still verifies the folder in full: an incomplete or unsigned tree fails
#    loudly and is never accepted (final review B2, M5 and M6).
# Usage: MacBundlerScriptTest.sh <farside-bundle.sh>
set -euo pipefail
bundler=$1
scratch=$(mktemp -d)
trap 'rm -rf -- "${scratch:?}"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

fake="$scratch/fakebin"; data="$scratch/data"; mkdir -p "$fake" "$data"
export FAKE_DATA="$data" FAKE_LOG="$scratch/tools.log"

# otool -L / -l / -D read data/<basename>.refs, .rpaths (a file without data is not a Mach-O: otool fails).
cat >"$fake/otool" <<'EOF'
#!/usr/bin/env bash
case "$1" in -L) k=refs ;; -l) k=rpaths ;; -D) exit 0 ;; *) exit 1 ;; esac
f="$FAKE_DATA/$(basename "$2").$k"
[ -f "$f" ] || { [ "$k" = rpaths ] && [ -f "$FAKE_DATA/$(basename "$2").refs" ] && { echo "$2:"; exit 0; }; exit 1; }
echo "$2:"
cat "$f"
EOF
# install_name_tool edits the same data: -change <old> <new>, -delete_rpath <path>, -add_rpath <path>, -id <name> (ignored).
cat >"$fake/install_name_tool" <<'EOF'
#!/usr/bin/env bash
file="${*: -1}"; b="$(basename "$file")"
echo "install_name_tool $*" >>"$FAKE_LOG"
args=("$@"); i=0
while [ "$i" -lt $(($# - 1)) ]; do
    case "${args[$i]}" in
        -id) i=$((i + 2)) ;;
        -change)
            old=${args[$((i + 1))]}; new=${args[$((i + 2))]}; : >"$FAKE_DATA/$b.refs.new"
            while IFS= read -r line; do printf '%s\n' "${line//"$old"/$new}" >>"$FAKE_DATA/$b.refs.new"; done <"$FAKE_DATA/$b.refs"
            mv "$FAKE_DATA/$b.refs.new" "$FAKE_DATA/$b.refs"; i=$((i + 3)) ;;
        -delete_rpath)
            old=${args[$((i + 1))]}; : >"$FAKE_DATA/$b.rpaths.new"
            while IFS= read -r line; do case "$line" in *"path $old "*) ;; *) printf '%s\n' "$line" >>"$FAKE_DATA/$b.rpaths.new" ;; esac; done <"$FAKE_DATA/$b.rpaths"
            mv "$FAKE_DATA/$b.rpaths.new" "$FAKE_DATA/$b.rpaths"; i=$((i + 2)) ;;
        -add_rpath)
            printf '          cmd LC_RPATH\n      cmdsize 32\n         path %s (offset 12)\n' "${args[$((i + 1))]}" >>"$FAKE_DATA/$b.rpaths"; i=$((i + 2)) ;;
        *) exit 1 ;;
    esac
done
exit 0
EOF
# codesign logs; --verify fails for a path that holds FAKE_BAD_SIGNATURE.
cat >"$fake/codesign" <<'EOF'
#!/usr/bin/env bash
echo "codesign $*" >>"$FAKE_LOG"
case "$1" in
    --verify) if [ -n "${FAKE_BAD_SIGNATURE:-}" ]; then case "${*: -1}" in *"$FAKE_BAD_SIGNATURE"*) exit 1 ;; esac; fi; exit 0 ;;
esac
exit 0
EOF
chmod +x "$fake/otool" "$fake/install_name_tool" "$fake/codesign"
export PATH="$fake:$PATH"

sys="	/usr/lib/libSystem.B.dylib (compatibility version 1.0.0, current version 1.0.0)"
rpblock() { printf '          cmd LC_RPATH\n      cmdsize 32\n         path %s (offset 12)\n' "$1"; }

# Sources: libfoo (absolute reference from the executable) needs libbar through @loader_path; a framework holds its binary and a helper.
src="$scratch/src"; bin="$scratch/build/bin"
mkdir -p "$src/lib" "$src/Fw.framework/Versions/A/Helpers" "$bin"
: >"$src/lib/libfoo.dylib"; : >"$src/lib/libbar.dylib"
: >"$src/Fw.framework/Versions/A/Fw"; : >"$src/Fw.framework/Versions/A/Helpers/hlp"
ln -s A "$src/Fw.framework/Versions/Current"
: >"$bin/exe"
printf '%s\n\t%s/lib/libfoo.dylib (compatibility version 1.0.0)\n\t%s/Fw.framework/Versions/A/Fw (compatibility version 1.0.0)\n' "$sys" "$src" "$src" >"$data/exe.refs"
: >"$data/exe.rpaths"
printf '%s\n\t@loader_path/libbar.dylib (compatibility version 1.0.0)\n' "$sys" >"$data/libfoo.dylib.refs"; : >"$data/libfoo.dylib.rpaths"
printf '%s\n' "$sys" >"$data/libbar.dylib.refs"; : >"$data/libbar.dylib.rpaths"
printf '%s\n' "$sys" >"$data/Fw.refs"; : >"$data/Fw.rpaths"
printf '%s\n' "$sys" >"$data/hlp.refs"; : >"$data/hlp.rpaths"
dest="$bin/Frameworks"
run() { /bin/bash "$bundler" --dest "$dest" --rpath @executable_path/Frameworks "$@" "$bin/exe"; }

# 1. first run: everything bundled, nothing absolute left, signed inside-out with the one identity (also the Mach-O file in a framework).
out=$(run --identity "Test Identity" 2>&1) || fail "the first run failed: $out"
[ -f "$dest/libfoo.dylib" ] && [ -f "$dest/libbar.dylib" ] && [ -f "$dest/Fw.framework/Versions/A/Fw" ] || fail "libraries were not copied: $(find "$dest")"
if grep -q "$src" "$data/exe.refs" "$data/libfoo.dylib.refs" 2>/dev/null; then fail "an absolute reference is left"; fi
grep -q '@rpath/libfoo.dylib' "$data/exe.refs" || fail "the executable does not name @rpath/libfoo.dylib"
sign_order=$(grep -E '^codesign --force' "$FAKE_LOG" | sed -e 's/^codesign --force --sign [^/]* //' -e "s|$dest/||" | tr '\n' '|')
case "$sign_order" in *libfoo.dylib*"Fw.framework/Versions/A/Helpers/hlp|Fw.framework|") ;; *) fail "signing order is not libraries, framework contents, framework: $sign_order" ;; esac
case "$sign_order" in *"Fw.framework/Versions/A/Fw|"*) fail "the framework's own binary was signed on its own: $sign_order" ;; esac
grep -qE '^codesign --force --sign Test Identity .*libbar.dylib$' "$FAKE_LOG" || fail "libbar.dylib was not signed with the identity: $(cat "$FAKE_LOG")"

# 2. second run: a no-op on a whole, signed tree. It verifies (codesign --verify) and never signs or rewrites again.
: >"$FAKE_LOG"
before=$(cd "$bin" && find . -type f -exec cksum {} + | sort | cksum)
out=$(run --identity "Test Identity" 2>&1) || fail "the second run failed: $out"
case "$out" in *"already bundled"*) ;; *) fail "the second run did not say it is a no-op: $out" ;; esac
[ "$before" = "$(cd "$bin" && find . -type f -exec cksum {} + | sort | cksum)" ] || fail "the second run changed files"
if grep -qE '^(codesign --force|install_name_tool)' "$FAKE_LOG"; then fail "the second run signed or rewrote: $(cat "$FAKE_LOG")"; fi
grep -q '^codesign --verify --deep --strict .*libfoo.dylib' "$FAKE_LOG" || fail "the second run did not verify the signatures: $(cat "$FAKE_LOG")"

# 3. S7: an incomplete tree is never accepted. A library gone from Frameworks (the executable is already rewritten, so no rebuild is possible).
mv "$dest/libbar.dylib" "$scratch/libbar.aside"
out=$(run --identity "Test Identity" 2>&1) && fail "an incomplete Frameworks folder was accepted: $out"
case "$out" in *"libbar.dylib"*"incomplete or unsigned"*) ;; *) fail "the incomplete tree is not named: $out" ;; esac
mv "$scratch/libbar.aside" "$dest/libbar.dylib"
# a framework gone
mv "$dest/Fw.framework" "$scratch/Fw.aside"
out=$(run --identity "Test Identity" 2>&1) && fail "a Frameworks folder without its framework was accepted: $out"
case "$out" in *"incomplete or unsigned"*) ;; *) fail "missing framework not reported: $out" ;; esac
mv "$scratch/Fw.aside" "$dest/Fw.framework"
# unsigned or invalidly signed
out=$(FAKE_BAD_SIGNATURE=libfoo.dylib run --identity "Test Identity" 2>&1) && fail "an invalidly signed library was accepted: $out"
case "$out" in *"libfoo.dylib is not validly signed"*"incomplete or unsigned"*) ;; *) fail "bad signature not named: $out" ;; esac
out=$(FAKE_BAD_SIGNATURE=Fw.framework run --identity "Test Identity" 2>&1) && fail "an invalidly signed framework was accepted: $out"
# a library that still names a Homebrew path (a run that was killed half way)
cp "$data/libbar.dylib.refs" "$scratch/libbar.refs.keep"
printf '%s\n\t/opt/homebrew/lib/libz.dylib (compatibility version 1.0.0)\n' "$sys" >"$data/libbar.dylib.refs"
out=$(run --identity "Test Identity" 2>&1) && fail "a library with an absolute reference was accepted: $out"
case "$out" in *"still names /opt/homebrew/lib/libz.dylib"*) ;; *) fail "absolute reference not named: $out" ;; esac
cp "$scratch/libbar.refs.keep" "$data/libbar.dylib.refs"
# a library that names a sibling the folder does not hold
printf '%s\n\t@rpath/libmissing.dylib (compatibility version 1.0.0)\n' "$sys" >"$data/libbar.dylib.refs"
out=$(run --identity "Test Identity" 2>&1) && fail "a library with a missing @rpath dependency was accepted: $out"
case "$out" in *"needs @rpath/libmissing.dylib"*) ;; *) fail "missing dependency not named: $out" ;; esac
cp "$scratch/libbar.refs.keep" "$data/libbar.dylib.refs"
# and the whole tree is accepted again once it is whole
out=$(run --identity "Test Identity" 2>&1) || fail "a restored tree was refused: $out"

# 4. without --identity nothing is signed here, so the folder is not required to be signed (the caller signs).
out=$(FAKE_BAD_SIGNATURE=libfoo.dylib run 2>&1) || fail "an unsigned run on a whole tree failed: $out"

echo "MacBundlerScriptTest: all checks passed"
