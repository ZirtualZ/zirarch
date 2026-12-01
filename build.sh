#!/bin/sh
# Build the Zirarch kernel and BOOT image (builds/zirarch-boot.img).
# FieldM is built on the phone, not here.
#
#   ./build.sh            build kernel (if needed) + boot image
#   ./build.sh --clean    force defconfig + full kernel rebuild
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
KERNEL="$ROOT/kernel"
OUT="$ROOT/builds/zirarch-boot.img"

CLEAN=0
for arg in "$@"; do
	case "$arg" in
		--clean) CLEAN=1 ;;
		-h|--help) sed -n 2,7p "$0"; exit 0 ;;
		*) echo "unknown option: $arg" >&2; exit 1 ;;
	esac
done

die() { echo "build.sh: $*" >&2; exit 1; }

[ -d "$KERNEL/.git" ] || die "no kernel tree; run ./bootstrap.sh first"
CROSS_COMPILE=${CROSS_COMPILE:-"$ROOT/arm-eabi-4.8/bin/arm-eabi-"}
[ -x "${CROSS_COMPILE}gcc" ] || die "missing toolchain: ${CROSS_COMPILE}gcc"
[ -s "$ROOT/inputs/stock-on5-boot.img" ] ||
	die "missing inputs/stock-on5-boot.img"
[ -d "$ROOT/on5-android-blobs/system" ] ||
	die "missing on5-android-blobs/ (extracted stock firmware)"
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)}

# The overlay scripts are written to run from inside kernel/.
# Sync the latest versions in so kernel/ never goes stale.
echo "==> syncing overlays/kernel -> kernel/"
cp -a "$ROOT/overlays/kernel/." "$KERNEL/"
chmod 755 "$KERNEL"/build-on5-*.sh 2>/dev/null || true

kmake() {
	make -C "$KERNEL" ARCH=arm CROSS_COMPILE="$CROSS_COMPILE" "$@"
}

if [ "$CLEAN" -eq 1 ] || [ ! -f "$KERNEL/.config" ]; then
	echo "==> defconfig"
	kmake lineage-on5ltetmo_defconfig
fi

echo "==> kernel (zImage)"
kmake -j"$JOBS" zImage
# gen_init_cpio is needed to pack the initramfs.
[ -x "$KERNEL/usr/gen_init_cpio" ] || kmake usr/gen_init_cpio

echo "==> boot image"
mkdir -p "$ROOT/builds"
OUTPUT="$OUT" "$KERNEL/build-on5-native-boot.sh"

[ -s "$OUT" ] || die "boot image was not created"
echo
echo "Boot image: $OUT"
echo "Size:       $(wc -c < "$OUT") bytes"
echo "sha256:     $(sha256sum "$OUT" | cut -d' ' -f1)"
echo "Flash with: ./flash.sh   (BOOT only, phone in TWRP)"
