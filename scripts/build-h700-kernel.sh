#!/usr/bin/env bash
#
# Build the H700 kernel, modules, device trees, TF-A and U-Boot from source.
# kernel/h700/README.md gives the origin of the patches and the configuration.
#
# Produces out/h700/kernel/, which scripts/build-h700.sh installs:
#   Image  dtbs/*.dtb  lib/modules/  lib/firmware/  kernel.config
#   u-boot-sunxi-with-spl.bin (LPDDR4 and LPDDR3)
#
# The build runs in an x86_64 Arch Linux container on the snapshot date of
# config/pacman.conf. The script skips the build when no input changed.
#
# Usage: ./scripts/build-h700-kernel.sh
#
# Environment:
#   ENGINE   docker | podman (default: docker if available)
#   FORCE=1  build again when no input changed
#   JOBS     number of compile jobs (default: one for each core)
#   ROMAKASE_BUILDER_IMAGE  use another builder image
#
set -euo pipefail

log() { printf '\033[1;35m==> h700-kernel:\033[0m %s\n' "$*"; }
die() { printf '\033[1;31m==> h700-kernel:\033[0m %s\n' "$*" >&2; exit 1; }

CROSS=aarch64-linux-gnu-
JOBS="${JOBS:-$(nproc)}"

apply_patches() {
  local tree="$1" patches="$2" p
  while IFS= read -r p; do
    patch -d "$tree" -p1 --forward --batch --quiet <"$p" || die "patch failed: $p"
  done < <(find "$patches" -name '*.patch' | LC_ALL=C sort)
}

check_dram_supply() {
  local node=/soc/i2c@7081400/pmic@34/regulators/dcdc3
  [[ "$(fdtget "$1" "$node" regulator-name)" == vdd-dram &&
     "$(fdtget -t u "$1" "$node" regulator-min-microvolt)" == 1100000 &&
     "$(fdtget -t u "$1" "$node" regulator-max-microvolt)" == 1200000 ]] ||
    die "$1 does not preserve the LPDDR4 and LPDDR3 supply voltages"
}

build_kernel() {
  log "kernel: apply patches"
  cd /build
  tar -xf /sources/linux-7.2.tar.xz
  apply_patches linux-7.2 /kernel/patches/linux
  cp -r /kernel/dts/. linux-7.2/arch/arm64/boot/dts/

  cd linux-7.2
  mkdir -p external-firmware/{panels,rtl_bt,rtw88}
  cp /kernel/firmware/panels/*.panel external-firmware/panels/
  cp /sources/rtl8821cs_{config,fw}.bin external-firmware/rtl_bt/
  cp /sources/rtw8821c_fw.bin external-firmware/rtw88/
  tar -xOf /sources/wireless-regdb-2026.05.30.tar.xz \
    wireless-regdb-2026.05.30/regulatory.db >external-firmware/regulatory.db
  tar -xOf /sources/wireless-regdb-2026.05.30.tar.xz \
    wireless-regdb-2026.05.30/regulatory.db.p7s >external-firmware/regulatory.db.p7s

  export ARCH=arm64 CROSS_COMPILE="$CROSS"
  ./scripts/kconfig/merge_config.sh -m /kernel/config /kernel/config.romakase >/dev/null
  make --quiet olddefconfig
  local line
  while IFS= read -r line; do
    grep -qxF -- "$line" .config || die "the kernel configuration does not keep $line"
  done < <(grep '^CONFIG_' /kernel/config.romakase)

  local dts dtb dtbs=()
  for dts in arch/arm64/boot/dts/allwinner/sun50i-h700-anbernic-*.dts; do
    dts="${dts#arch/arm64/boot/dts/}"
    dtbs+=("${dts%.dts}.dtb")
  done

  log "kernel: compile Image, modules and ${#dtbs[@]} device trees with $JOBS jobs"
  make --quiet -j"$JOBS" DTC_FLAGS=-@ Image modules "${dtbs[@]}"
  make --quiet INSTALL_MOD_PATH=/build/out INSTALL_MOD_STRIP=1 modules_install

  log "kernel: compile the joypad driver"
  mkdir -p /build/joypad
  tar -xf /sources/rocknix-joypad.tar.gz -C /build/joypad --strip-components=1
  make --quiet -j"$JOBS" DEVICE=H700 M=/build/joypad modules

  local release
  release="$(make --silent kernelrelease)"
  "${CROSS}strip" --strip-debug /build/joypad/*.ko
  install -Dm644 -t "/build/out/lib/modules/$release/rocknix-joypad" /build/joypad/*.ko
  rm -f "/build/out/lib/modules/$release"/{build,source}
  depmod -b /build/out "$release"

  install -Dm644 arch/arm64/boot/Image /build/out/Image
  install -Dm644 .config /build/out/kernel.config
  install -Dm644 -t /build/out/dtbs arch/arm64/boot/dts/allwinner/sun50i-h700-anbernic-*.dtb
  for dtb in /build/out/dtbs/*.dtb; do check_dram_supply "$dtb"; done
  mkdir -p /build/out/lib/firmware
  cp -r external-firmware/. /build/out/lib/firmware/
  unset ARCH CROSS_COMPILE
}

build_uboot() {
  log "U-Boot: apply patches"
  cd /build
  mkdir -p u-boot tf-a stub
  tar -xf /sources/u-boot-2026.01.tar.gz -C u-boot --strip-components=1
  tar -xf /sources/trusted-firmware-a-2.12.0.tar.gz -C tf-a --strip-components=1
  tar -xf /sources/h700-suspend-stub.tar.gz -C stub --strip-components=1
  apply_patches u-boot /kernel/patches/u-boot
  apply_patches tf-a /kernel/patches/tf-a
  cp /kernel/u-boot/*_defconfig u-boot/configs/

  # TF-A copies the stub for the memory type to SRAM. The stub runs while the memory sleeps.
  local type
  for type in lpddr4 lpddr3; do
    log "suspend stub: compile $type"
    mkdir -p "stub/$type"
    make --quiet -C "stub/$type" -f /build/stub/Makefile SRC_DIR=/build/stub UBOOT_DIR=/build/u-boot \
      ATF_DIR=/build/tf-a DEFCONFIG="/build/u-boot/configs/anbernic_rg35xx_h700_${type}_defconfig" \
      OUT="suspend_stub_$type.bin" CROSS_COMPILE="$CROSS"
  done

  log "TF-A: compile BL31"
  make --quiet -C tf-a -j"$JOBS" CROSS_COMPILE="$CROSS" PLAT=sun50i_h616 DEBUG=0 \
    BUILD_MESSAGE_TIMESTAMP="\"$KBUILD_BUILD_TIMESTAMP\"" SUNXI_SYSTEM_SUSPEND=1 \
    SUNXI_SUSPEND_STUB=/build/stub/suspend_stub_lpddr4.bin \
    SUNXI_SUSPEND_STUB2=/build/stub/suspend_stub_lpddr3.bin bl31

  # Apply boot-time detection only after the two suspend stubs have copied
  # the original DRAM driver. Resume must never probe RAM that holds a game.
  local p
  for p in uboot-check-memory.patch tetsu-dram.patch; do
    patch -d u-boot -p1 --fuzz=0 --forward --batch --quiet <"/sources/$p" || die "patch failed: $p"
  done
  apply_patches u-boot /kernel/patches/spl

  # Derive the cold boot settings from the same two defconfigs as resume.
  local base=u-boot/configs/anbernic_rg35xx_h700 auto=u-boot/configs/romakase_h700_defconfig
  sed 's/^CONFIG_SUNXI_DRAM_H616_LPDDR4=y$/CONFIG_SUNXI_DRAM_H616_LPDDR4_OR_LPDDR3=y/' \
    "${base}_lpddr4_defconfig" >"$auto"
  sed -nE '
    s/^CONFIG_DRAM_SUNXI_(DX_ODT|DX_DRI|CA_DRI|ODT_EN|TPR6|TPR10|TPR11|TPR12)=/CONFIG_DRAM_SUNXI_LPDDR3_\1=/p
    s/^CONFIG_AXP_DCDC3_VOLT=/CONFIG_DRAM_SUNXI_LPDDR3_VOLT=/p
  ' "${base}_lpddr3_defconfig" >>"$auto"

  log "U-Boot: compile with LPDDR4/LPDDR3 detection"
  make --quiet -C u-boot CROSS_COMPILE="$CROSS" romakase_h700_defconfig
  # OpenSSL 4 has no engines. The U-Boot tools need only the names of the functions.
  make --quiet -C u-boot -j"$JOBS" CROSS_COMPILE="$CROSS" HOSTCFLAGS=-DOPENSSL_ENGINE_STUBS \
    BL31=/build/tf-a/build/sun50i_h616/release/bl31.bin
  local setting
  for setting in CONFIG_SUNXI_DRAM_H616_LPDDR4_OR_LPDDR3=y CONFIG_DRAM_CLK=672 \
    CONFIG_AXP_DCDC3_VOLT=1100 CONFIG_DRAM_SUNXI_LPDDR3_VOLT=1200; do
    grep -qxF "$setting" u-boot/.config || die "U-Boot did not keep $setting"
  done
  while IFS= read -r setting; do
    grep -qxF "$setting" u-boot/.config || die "U-Boot did not keep $setting"
  done < <(grep '^CONFIG_DRAM_SUNXI_' "$auto")
  check_dram_supply u-boot/u-boot.dtb
  install -Dm644 u-boot/u-boot-sunxi-with-spl.bin /build/out/u-boot-sunxi-with-spl.bin
}

if [[ "${1:-}" == --in-container ]]; then
  log "install the tools from the Arch Linux snapshot $SNAPSHOT"
  echo "Server = https://archive.archlinux.org/repos/$SNAPSHOT/\$repo/os/\$arch" >/etc/pacman.d/mirrorlist
  grep -q '^DisableSandbox' /etc/pacman.conf || sed -i '/^\[options\]/a DisableSandbox' /etc/pacman.conf
  pacman -Syy --noconfirm --needed archlinux-keyring >/dev/null
  pacman -Suu --noconfirm --needed base-devel bc cpio dtc gnutls kmod openssl python \
    python-pyelftools python-setuptools swig xz aarch64-linux-gnu-gcc >/dev/null

  # Fixed values make two builds of the same input give the same files.
  KBUILD_BUILD_TIMESTAMP="$(date -u -d "${SNAPSHOT//\//-}")"
  SOURCE_DATE_EPOCH="$(date -u -d "${SNAPSHOT//\//-}" +%s)"
  export KBUILD_BUILD_TIMESTAMP SOURCE_DATE_EPOCH
  export KBUILD_BUILD_USER=romakase KBUILD_BUILD_HOST=romakase KBUILD_BUILD_VERSION=1

  find /build -mindepth 1 -delete
  build_uboot # the short part first, so that an error shows early
  build_kernel
  rm -rf /out/new
  cp -r /build/out /out/new
  chown -R "$HOST_UID:$HOST_GID" /out/new
  find /build -mindepth 1 -delete
  exit 0
fi

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ENGINE="${ENGINE:-$(command -v docker >/dev/null && echo docker || echo podman)}"
IMAGE="${ROMAKASE_BUILDER_IMAGE:-docker.io/library/archlinux:base-devel}"
KERNEL="$ROOT/kernel/h700"
SOURCES="$ROOT/work/h700/sources"
OUT="$ROOT/out/h700/kernel"

SNAPSHOT="$(sed -nE 's|^Server = https://archive.archlinux.org/repos/([0-9]{4}/[0-9]{2}/[0-9]{2})/.*|\1|p' "$ROOT/config/pacman.conf" | head -n1)"
[[ -n "$SNAPSHOT" ]] || die "could not read the snapshot date from config/pacman.conf"

stamp="$( (cd "$ROOT" && echo "$SNAPSHOT" &&
  find kernel/h700 scripts/build-h700-kernel.sh config/h700/boards.tsv -type f ! -name '*.md' -print0 |
  LC_ALL=C sort -z | xargs -0 sha256sum) | sha256sum | cut -d' ' -f1)"
if [[ "${FORCE:-0}" != 1 && -f "$OUT/.stamp" && "$(<"$OUT/.stamp")" == "$stamp" ]]; then
  log "out/h700/kernel is up to date"
  exit 0
fi

mkdir -p "$SOURCES" "$ROOT/out/h700/kernel.build"
while IFS=$'\t' read -r file sha url; do
  [[ "$file" == \#* || -z "$file" ]] && continue
  if ! echo "$sha  $SOURCES/$file" | sha256sum --check --status 2>/dev/null; then
    log "download $file"
    curl -fL --silent --show-error --retry 5 --retry-delay 3 -o "$SOURCES/$file.part" "$url"
    echo "$sha  $SOURCES/$file.part" | sha256sum --check --status || die "wrong SHA-256: $url"
    mv "$SOURCES/$file.part" "$SOURCES/$file"
  fi
done <"$KERNEL/sources.tsv"

"$ENGINE" run --rm --platform linux/amd64 \
  -v "$KERNEL:/kernel:ro" \
  -v "$SOURCES:/sources:ro" \
  -v "$ROOT/scripts/build-h700-kernel.sh:/build-h700-kernel.sh:ro" \
  -v "$ROOT/out/h700/kernel.build:/out" \
  -v romakase-h700-kernel:/build \
  -v romakase-pacman-cache:/var/cache/pacman/pkg \
  -e SNAPSHOT="$SNAPSHOT" -e JOBS="$JOBS" -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" \
  "$IMAGE" bash /build-h700-kernel.sh --in-container

awk -F'\t' '
  /^#|^$/ {next}
  NF != 5 || id[$1]++ || file[$2]++ {print "Invalid or duplicate board: " $0 > "/dev/stderr"; exit 1}
' "$ROOT/config/h700/boards.tsv"
while IFS=$'\t' read -r board dtb _; do
  [[ "$board" == \#* || -z "$board" ]] && continue
  [[ -f "$ROOT/out/h700/kernel.build/new/dtbs/$dtb" ]] || die "no device tree for $board: $dtb"
done <"$ROOT/config/h700/boards.tsv"

echo "$stamp" >"$ROOT/out/h700/kernel.build/new/.stamp"
rm -rf "$OUT"
mv "$ROOT/out/h700/kernel.build/new" "$OUT"
rmdir "$ROOT/out/h700/kernel.build"
log "done: $(du -sh "$OUT" | cut -f1) in out/h700/kernel"
