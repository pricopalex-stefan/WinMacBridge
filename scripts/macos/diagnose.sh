#!/bin/sh
# Read-only. IOUSBDeviceInterface is the peripheral side, unlike the IOUSB host tree.
set -eu
export LC_ALL=C
ports=$(ioreg -r -c IOUSBDeviceInterface -l -w0 | awk '
/^\+-o / {publicData = ($2 ~ /^AppleUSBNCMData@/); configured = "unknown"}
publicData && /"IsActive" =/ {configured = $NF}
publicData && /"BSD Name" =/ {
  gsub(/"/,"",$NF)
  if ($NF ~ /^en[0-9]+$/) print $NF,configured
}')
active=$(printf '%s\n' "$ports" | awk '$2=="Yes" {print $1}')
if [ "$#" -gt 0 ] && [ "$1" = "--interface" ]; then
  [ "$(printf '%s\n' "$active" | awk 'NF {n++} END {print n+0}')" = 1 ] || {
    echo 'Expected exactly one configured public NCM function.' >&2; exit 1;
  }
  echo "$active"
  exit 0
fi
printf 'macOS %s (%s), %s, %s\n' "$(sw_vers -productVersion)" "$(sw_vers -buildVersion)" \
  "$(sysctl -n hw.model)" "$(sysctl -n machdep.cpu.brand_string)"
wifi=$(networksetup -listallhardwareports | awk '/^Hardware Port: (Wi-Fi|AirPort)$/ {getline; print $2; exit}')
uplink=$(route -n get default 2>/dev/null | awk '/interface:/ {print $2}')
printf 'Wi-Fi %s, default IPv4 route via %s, forwarding %s\n' "$wifi" "$uplink" "$(sysctl -n net.inet.ip.forwarding)"
if [ -n "$wifi" ]; then ifconfig "$wifi" | awk '/status:/ {print "Wi-Fi",$0}'; fi
if [ -z "$wifi" ] || [ "$wifi" != "$uplink" ]; then echo 'Check Wi-Fi and VPN routing before testing.'; fi
ioreg -r -c IOUSBDeviceController -l -w0 -d1 | awk '
/"DeviceDescription" = .*AppleUSBNCM/ {
  for(i=1;i<=NF;i++) if ($i ~ /productID|vendorID/) {split($i,p,"="); printf "%s=0x%04x ",p[1],p[2]}
  print ""
}
/"CurrentState" = .*"ConnectionSpeedDescription"/ {
  for(i=1;i<=NF;i++) if ($i ~ /"DeviceState"|"SelectedConfiguration"|"ConnectionSpeedDescription"|"SoftwareLinkState"/) {sub(/}$/,"",$i); print " ",$i}
}' FS=','
nat=/Library/Preferences/SystemConfiguration/com.apple.nat.plist
if [ -r "$nat" ]; then
  for key in Enabled PrimaryInterface.Device SharingDevices; do
    format=raw
    if [ "$key" = SharingDevices ]; then format=json; fi
    value=$(plutil -extract "NAT.$key" "$format" -o - "$nat" 2>/dev/null || true)
    [ -z "$value" ] || printf 'Internet Sharing %s %s\n' "$key" "$value"
  done
fi
if [ -z "$ports" ]; then echo 'No public Apple NCM functions found.'; exit 1; fi
echo "$ports" | while read -r dev configured; do
  printf '%s USB configured=%s\n' "$dev" "$configured"
  ifconfig "$dev" | awk '/status:|inet |media:/ {print}'
  networksetup -listnetworkserviceorder | awk -v d="$dev" '
    $NF == d ")" {print "  Network service",last; matched=1}
    {last=$0} END {if(!matched) print "  No network service listed"}'
done
for b in $(ifconfig -l); do
  case "$b" in
    bridge[0-9]*) echo "$b"; ifconfig "$b" | awk '/member:|inet |status:/ {print}';;
  esac
done
printf 'Check the sharing destination for %s and its bridge IPv4 address. Membership alone does not prove NAT.\n' "$active"
