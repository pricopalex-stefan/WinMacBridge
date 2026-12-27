#!/bin/sh
# No network changes. Open the Apple Sharing pane only on explicit request.
set -eu
here=$(CDPATH='' cd "$(dirname "$0")" && pwd)
dev=$("$here/diagnose.sh" --interface)
port=$(networksetup -listallhardwareports | awk -v dev="$dev" '
  /^Hardware Port:/ {sub(/^Hardware Port: /,""); name=$0}
  $1=="Device:" && $2==dev {print name; exit}')
[ -n "$port" ] || { echo "No hardware port for $dev" >&2; exit 1; }
echo "Public USB Ethernet destination: $port."
echo 'In General > Sharing > Internet Sharing, record existing settings first.'
echo 'Choose Wi-Fi as source, add the identified port and keep other intended destinations. Leave private interfaces alone.'
echo 'If absent, see docs/setup.md. Restore previous sharing settings to undo.'
case "$#" in
  0) ;;
  1) [ "$1" = --open ] || exit 2
     open 'x-apple.systempreferences:com.apple.Sharing-Settings.extension';;
  *) exit 2;;
esac
