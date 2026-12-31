#!/usr/bin/env bash
# Makes the key and signature used in test_core.cpp. The message is: public key (hex), reply id, content, joined by newlines.
set -euo pipefail
dir="$(mktemp -d)"
trap 'rm -rf "${dir}"' EXIT
openssl genpkey -algorithm ed25519 -out "${dir}/key.pem"
key="$(openssl pkey -in "${dir}/key.pem" -pubout -outform DER | tail -c 32 | od -An -v -tx1 | tr -d ' \n')"
printf '%s\n%s\n%s' "${key}" "post_0001" $'Hello\nworld' > "${dir}/message"
openssl pkeyutl -sign -inkey "${dir}/key.pem" -rawin -in "${dir}/message" -out "${dir}/sig"
echo "key ${key}"
echo "sig $(od -An -v -tx1 "${dir}/sig" | tr -d ' \n')"
