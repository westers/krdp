#!/bin/bash
# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Makes the code-signing identity "Farside Local Signing" in its own keychain. RUN BY STEVE AT THE MAC, in a terminal:
# it asks for the keychain password at these prompts (typed at the prompt, never on a command line): create-keychain
# twice (new + confirm), unlock-keychain once, set-key-partition-list once.
# The KEYCHAIN password is never in an argument list. The random one-time PKCS#12 password DOES appear briefly in the
# argv of `security import -P`; it is random, short-lived and protects only a temporary file in a 0700 directory that is
# deleted at the end.
set -euo pipefail

NAME="Farside Local Signing"
KEYCHAIN="$HOME/Library/Keychains/farside-signing.keychain-db"

if [ -e "$KEYCHAIN" ]; then
    echo "The keychain $KEYCHAIN already exists (a new identity needs a new keychain). To start over, run:" >&2
    echo "  security delete-keychain \"$KEYCHAIN\"" >&2
    echo "then run this script again. (This only deletes that one keychain file.)" >&2
    exit 1
fi

WORK=$(mktemp -d "${TMPDIR:-/tmp}/farside-sign.XXXXXX")
chmod 700 "$WORK"
cleanup() { if [ -d "${WORK:?}" ]; then rm -rf "${WORK:?}"; fi; }
trap cleanup EXIT

cat >"$WORK/openssl.cnf" <<CNF
[req]
distinguished_name = dn
x509_extensions = ext
prompt = no
[dn]
CN = $NAME
[ext]
basicConstraints = critical,CA:false
keyUsage = critical,digitalSignature
extendedKeyUsage = critical,codeSigning
CNF

# /usr/bin/openssl (LibreSSL) writes a PKCS#12 that `security import` accepts. The export password must be NON-EMPTY:
# `security import` fails with "MAC verification failed" on an empty one. It is random, lives only in this shell's
# environment for the openssl calls (never in their arguments), and protects only the temporary file deleted at exit.
P12PW=$(/usr/bin/openssl rand -hex 16)
/usr/bin/openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -config "$WORK/openssl.cnf" -keyout "$WORK/key.pem" -out "$WORK/cert.pem"
P12PW="$P12PW" /usr/bin/openssl pkcs12 -export -inkey "$WORK/key.pem" -in "$WORK/cert.pem" -name "$NAME" -out "$WORK/identity.p12" -passout env:P12PW

echo "Choose a password for the new keychain (you type it twice):"
security create-keychain "$KEYCHAIN"
security set-keychain-settings "$KEYCHAIN"   # no -l, -u or -t: no auto-lock (no idle timeout, no lock on sleep); Steve's decision 2026-12-09
security unlock-keychain "$KEYCHAIN"
security import "$WORK/identity.p12" -k "$KEYCHAIN" -P "$P12PW" -T /usr/bin/codesign
echo "Type the keychain password once more so codesign may use the key without asking each time:"
security set-key-partition-list -S apple-tool:,apple:,codesign: -s "$KEYCHAIN" >/dev/null

cp "$WORK/cert.pem" "$HOME/farside-signing-cert.pem"   # the PUBLIC certificate only (never the key): for the trust fallback and for checks
security show-keychain-info "$KEYCHAIN"                 # read-only: must say "no-timeout" (Steve's no-auto-lock decision, D12)
HASH=$(/usr/bin/openssl x509 -in "$WORK/cert.pem" -noout -fingerprint -sha1 | sed 's/.*=//; s/://g')
echo
echo "Identity: $NAME"
echo "Keychain: $KEYCHAIN"
echo "SHA-1:    $HASH"
echo
echo "Build with:  -DFARSIDE_CODESIGN_IDENTITY=\"$NAME\" -DFARSIDE_CODESIGN_KEYCHAIN=\"$KEYCHAIN\""
echo "Test with:   FARSIDE_TEST_CODESIGN_IDENTITY=\"$NAME\" FARSIDE_TEST_CODESIGN_KEYCHAIN=\"$KEYCHAIN\""
echo "If codesign says the certificate is not trusted, the (Steve-only) fallback is:"
echo "  security add-trusted-cert -p codeSign -k \"$KEYCHAIN\" \"$HOME/farside-signing-cert.pem\""
