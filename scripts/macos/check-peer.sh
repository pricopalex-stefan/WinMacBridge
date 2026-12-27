#!/bin/sh
set -eu
[ "$#" = 1 ] || { echo "Usage: $0 WINDOWS_TAP_IPV4" >&2; exit 2; }
peer=$1
echo "$peer" | awk -F. 'NF!=4 {exit 1} {for(i=1;i<=4;i++) if($i !~ /^[0-9]+$/ || $i>255) exit 1}' || exit 2
dev=$("$(dirname "$0")/diagnose.sh" --interface)
via=$(route -n get "$peer" | awk '/interface:/ {print $2}')
if [ "$via" != "$dev" ]; then
  case "$via" in
    bridge[0-9]*) ifconfig "$via" | awk -v d="$dev" '/member:/ && $2==d {found=1} END {exit !found}' ||
        { echo "$dev is not a member of $via" >&2; exit 1; };;
    *) echo "Unexpected route through $via" >&2; exit 1;;
  esac
fi
echo "Windows route uses $via. Confirm the peer MAC on $dev if this bridge has other members."
ping -b "$via" -c 5 "$peer"
arp -n "$peer"
