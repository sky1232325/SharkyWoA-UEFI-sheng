#!/usr/bin/env bash
# One-click reboot from macOS 27.3 directly into Windows 11 ARM64
# on Xiaomi Pad 6S Pro (sheng) Unified Starry-Night Boot Menu.
set -euo pipefail

if [[ "${EUID:-$(id -u)}" -ne 0 ]]; then
  exec sudo "$0" "$@"
fi

# Locate the shared FAT32 EFI System Partition (winesp / EFI) containing Windows bootmgfw.efi
MNT="$(mktemp -d /tmp/sharky_esp.XXXXXX)"
DEV=""
cleanup() {
  if mount | grep -q " on ${MNT} "; then
    umount "${MNT}" >/dev/null 2>&1 || true
  fi
  rmdir "${MNT}" >/dev/null 2>&1 || true
}
trap cleanup EXIT

for cand in /dev/disk0s* /dev/disk1s* /dev/disk2s*; do
  [[ -b "$cand" ]] || continue
  if mount -t msdos "$cand" "$MNT" >/dev/null 2>&1; then
    if [[ -f "${MNT}/EFI/Microsoft/Boot/bootmgfw.efi" ]]; then
      DEV="$cand"
      break
    fi
    umount "$MNT" >/dev/null 2>&1 || true
  fi
done

if [[ -z "$DEV" ]]; then
  echo "[ERROR] Could not locate FAT32 ESP with /EFI/Microsoft/Boot/bootmgfw.efi" >&2
  exit 1
fi

CFG="${MNT}/sharky-boot.cfg"
TMP_CFG="${MNT}/sharky-boot.cfg.tmp"
if [[ -f "$CFG" ]]; then
  grep -viE '^[[:space:]]*(once|boot_once)[[:space:]]*=' "$CFG" > "$TMP_CFG" || true
else
  : > "$TMP_CFG"
fi
printf 'once=windows\n' >> "$TMP_CFG"
mv "$TMP_CFG" "$CFG"
sync

echo "[switch-to-windows] Set once=windows on ${DEV} (${CFG}). Rebooting..."
umount "$MNT"
reboot
