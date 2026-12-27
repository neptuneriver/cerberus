#!/bin/bash
# Asks for your Wi-Fi, makes a key, and writes secrets.yaml. Nothing leaves your Mac.
set -euo pipefail
cd "$(dirname "$0")"
umask 077

if [ -e secrets.yaml ]; then
  read -r -p "secrets.yaml is already there. Write a new one? The board then needs its key again. [y/N] " a
  case "$a" in [yY]*) ;; *) echo "Left it alone."; exit 0 ;; esac
fi

read -r -p "Wi-Fi name (the 2.4 GHz one): " name
read -r -s -p "Wi-Fi password (not shown): " pass; echo
[ -n "$name" ] || { echo "The name is empty. Nothing written."; exit 1; }
[ ${#pass} -ge 8 ] || { echo "A Wi-Fi password has at least 8 characters. Nothing written."; exit 1; }

# YAML in single quotes: only a quote itself needs doubling.
q=\'
name=${name//$q/$q$q}
pass=${pass//$q/$q$q}
key=$(openssl rand -base64 32)

{
  echo "wifi_name: '$name'"
  echo "wifi_password: '$pass'"
  echo "api_key: '$key'"
} > secrets.yaml
echo "Wrote secrets.yaml, readable only by you."
if command -v pbcopy >/dev/null; then
  printf %s "$key" | pbcopy
  echo "The key is on your clipboard. Save it in KeePassXC: Home Assistant asks for it once."
else
  echo "Home Assistant asks once for the api_key in that file."
fi
