#!/usr/bin/env bash
# Flash Zirarch from TWRP over adb.
#
#   ./flash.sh                 BOOT only (mmcblk0p9)  <- normal use
#   ./flash.sh --with-system   BOOT + SYSTEM (mmcblk0p19); wipes live changes
#   ./flash.sh --restore FILE  write a boot backup back to mmcblk0p9
#
# Never writes any other partition. Always backs up BOOT first.
set -euo pipefail

cd "$(dirname "$0")"

BOOT_PART=/dev/block/mmcblk0p9
SYSTEM_PART=/dev/block/mmcblk0p19
BOOT_IMG=builds/zirarch-boot.img
SYSTEM_IMG=builds/zirarch-debian-system.img
SSH_KEY=${SSH_KEY:-$HOME/.ssh/zirarch_ed25519}
PHONE=192.168.7.2

WITH_SYSTEM=0
RESTORE=
while [ $# -gt 0 ]; do
	case "$1" in
		--with-system) WITH_SYSTEM=1 ;;
		--restore) RESTORE=${2:?--restore needs a file}; shift ;;
		-h|--help) sed -n 2,8p "$0"; exit 0 ;;
		*) echo "unknown option: $1" >&2; exit 1 ;;
	esac
	shift
done

die() { echo "flash.sh: $*" >&2; exit 1; }

# 1. Phone must be in TWRP.
state=$(adb get-state 2>/dev/null || true)
[ "$state" = recovery ] ||
	die "phone not in TWRP (adb state: ${state:-none}). Boot TWRP: Vol Up + Home + Power"
adb shell "[ -b $BOOT_PART ]" || die "$BOOT_PART not found on device"

# 2. Back up the current BOOT, always.
mkdir -p backups
backup="backups/boot-$(date +%Y%m%d-%H%M%S).img"
echo "==> backing up BOOT to $backup"
adb exec-out "dd if=$BOOT_PART bs=1M 2>/dev/null" > "$backup"
size=$(wc -c < "$backup")
[ "$size" -gt 1048576 ] || die "backup looks wrong ($size bytes); aborting"
echo "    $size bytes"

# Push a file to /tmp on the device and check its sha256 there.
push_verified() {
	local file=$1 remote=$2 want got
	want=$(sha256sum "$file" | cut -d' ' -f1)
	adb push "$file" "$remote" >/dev/null
	got=$(adb shell "sha256sum $remote" | cut -d' ' -f1 | tr -d '\r')
	[ "$want" = "$got" ] || die "checksum mismatch for $file on device"
}

flash_boot() {
	local img=$1
	[ -s "$img" ] || die "missing $img"
	echo "==> flashing BOOT ($BOOT_PART) from $img"
	push_verified "$img" /tmp/zirarch-boot.img
	adb shell "dd if=/tmp/zirarch-boot.img of=$BOOT_PART bs=1M conv=fsync && sync && rm /tmp/zirarch-boot.img"
}

if [ -n "$RESTORE" ]; then
	flash_boot "$RESTORE"
else
	flash_boot "$BOOT_IMG"
fi

# 3. SYSTEM only on explicit request.
if [ "$WITH_SYSTEM" -eq 1 ]; then
	[ -s "$SYSTEM_IMG" ] || die "missing $SYSTEM_IMG"
	echo
	echo "WARNING: this overwrites SYSTEM ($SYSTEM_PART) with $SYSTEM_IMG"
	echo "built $(date -r "$SYSTEM_IMG")."
	echo "Every live change made on the phone since then is lost."
	echo "/data (apps & files on USERDATA) is not touched."
	read -r -p "Type ERASE SYSTEM to continue: " answer
	[ "$answer" = "ERASE SYSTEM" ] || die "cancelled (BOOT was already flashed)"
	echo "==> flashing SYSTEM (streamed, compressed)"
	gzip -c "$SYSTEM_IMG" |
		adb shell "gzip -dc | dd of=$SYSTEM_PART bs=4M conv=fsync && sync"
fi

# 4. Reboot and wait for SSH over USB.
echo "==> rebooting"
adb reboot
echo "    waiting for $PHONE (up to 120 s)..."
for _ in $(seq 1 60); do
	if ping -c1 -W1 "$PHONE" >/dev/null 2>&1; then
		echo "    phone is up"
		exec ssh -i "$SSH_KEY" -o IdentitiesOnly=yes root@"$PHONE"
	fi
	sleep 2
done
echo "No ping after 120 s. Check the host USB network profile (zirarch-usb)."
echo "To undo: boot TWRP and run ./flash.sh --restore $backup"
