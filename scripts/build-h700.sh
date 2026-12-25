#!/usr/bin/env bash
#
# Build a bootable Romakase SD card image for Anbernic Allwinner H700 handhelds
# (RG35XX Plus / H / SP / 2024 / Pro, RG40XX H / V, RG28XX, RG34XX / SP, RG CubeXX).
#
# Produces:
#   out/h700/repo/                    local aarch64 [romakase] pacman repo
#   out/h700/kernel/                  kernel, modules, device trees and U-Boot
#   out/h700/mesa/                    Mesa for the Mali-G31, without LLVM
#   out/h700/u-boot-sunxi-with-spl[-lpddr3].bin  U-Boot + SPL + TF-A BL31
#   out/h700/romakase-h700.sfs        read-only root (SquashFS, zstd)
#   out/h700/romakase-h700[-lpddr3].img      raw MBR SD card image
#   out/h700/romakase-h700[-lpddr3].img.zst  compressed image to flash
#   out/h700/update/                  update bundle for romakase-update
#
# Partition layout (MBR so U-Boot SPL at 8 KiB does not collide with GPT):
#   0..4 MiB     MBR (LBA 0) + u-boot-sunxi-with-spl.bin at 8 KiB (seek=8 bs=1024)
#   Partition 1  ROMAKASE  1536 MiB  FAT32  extlinux.conf, Image, initramfs, dtb.img, romakase.sfs
#   Partition 2  SHARE      256 MiB  ext4   /userdata (grown on first boot)
#
# Usage: ./scripts/build-h700.sh [kernel] [mesa] [base] [repo] [uboot] [rootfs] [image]
#        (default: all)
# To assemble a second card from the same rootfs and update files:
#   H700_RAM=lpddr3 H700_BOARD=rg40xx-v-v2 ./scripts/build-h700.sh uboot repack
#
# Environment:
#   ENGINE           docker | podman (default: docker if available)
#   H700_BOARD       board ID from config/h700/boards.tsv (default: rg35xx-plus)
#   H700_RAM         lpddr4 (default) or lpddr3; selects the SPL before dtb.img is read
#   H700_KERNEL_DIR  directory with another H700 kernel (Image, dtbs/*.dtb, lib/modules/,
#                    u-boot-sunxi-with-spl[-lpddr3].bin). The stage "kernel" then does nothing.
#   UBOOT_BIN        another u-boot-sunxi-with-spl.bin
#   FORCE=1          rebuild local packages even when up to date
#   SFS_LEVEL        zstd level for SquashFS (default: 19)
#   IMG_LEVEL        zstd level for .img.zst (default: 19)
#   NO_ZST=1         skip compressing the disk image
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ENGINE="${ENGINE:-$(command -v docker >/dev/null && echo docker || echo podman)}"
WORK="$ROOT/work/h700"
OUT="$ROOT/out/h700"
OUT_REPO="$OUT/repo"
BOARDS_TSV="$ROOT/config/h700/boards.tsv"
H700_BOARD="${H700_BOARD:-rg35xx-plus}"
H700_RAM="${H700_RAM:-lpddr4}"
PACKAGES="$ROOT/scripts/h700-packages.sh"
# The build container holds the "build" packages of the lock, so its name follows the lock.
BASE_IMG="romakase-h700-build:$(sha256sum "$ROOT/config/h700/packages.lock" | cut -c1-12)"
WORK_VOL="${ROMAKASE_WORK_VOL:-romakase-h700-work}"
X86_BUILDER_IMG="${ROMAKASE_BUILDER_IMAGE:-docker.io/library/archlinux:base-devel}"
CUSTOM_KERNEL="${H700_KERNEL_DIR:-}"
KERNEL_DIR="${CUSTOM_KERNEL:-$OUT/kernel}"

STAGES=("$@")
((${#STAGES[@]})) || STAGES=(kernel mesa base repo uboot rootfs image)
for s in "${STAGES[@]}"; do
  case "$s" in kernel | mesa | base | repo | uboot | rootfs | image | repack) ;; *) echo "unknown stage: $s" >&2; exit 1 ;; esac
done

log() { printf '\033[1;35m==> build-h700:\033[0m %s\n' "$*"; }
die() { printf '\033[1;31m==> build-h700:\033[0m %s\n' "$*" >&2; exit 1; }

BOARD_DTB="$(awk -F'\t' -v b="$H700_BOARD" '$1 == b { print $2; exit }' "$BOARDS_TSV")"
[[ -n "$BOARD_DTB" ]] || die "unknown H700_BOARD '$H700_BOARD' (see config/h700/boards.tsv)"
case "$H700_RAM" in
  lpddr4) UBOOT_NAME=u-boot-sunxi-with-spl.bin; IMG_NAME=romakase-h700.img ;;
  lpddr3) UBOOT_NAME=u-boot-sunxi-with-spl-lpddr3.bin; IMG_NAME=romakase-h700-lpddr3.img ;;
  *) die "unknown H700_RAM '$H700_RAM' (use lpddr4 or lpddr3)" ;;
esac

mkdir -p "$WORK" "$OUT" "$OUT_REPO"

stage_kernel() {
  if [[ -n "$CUSTOM_KERNEL" ]]; then
    log "using the kernel in $CUSTOM_KERNEL"
    return 0
  fi
  ENGINE="$ENGINE" "$ROOT/scripts/build-h700-kernel.sh"
}

stage_mesa() {
  ENGINE="$ENGINE" "$ROOT/scripts/build-h700-mesa.sh"
}

stage_base() {
  "$PACKAGES" fetch
  if "$ENGINE" image inspect "$BASE_IMG" >/dev/null 2>&1; then
    log "$BASE_IMG is up to date"
    return 0
  fi
  log "building $BASE_IMG from the locked packages"
  local context file
  context="$(mktemp -d "$WORK/base.XXXXXX")"
  while read -r file; do ln "$WORK/packages/$file" "$context/"; done < <("$PACKAGES" list build)
  # ADD unpacks each package. The build needs no pacman database, only these files.
  "$ENGINE" build --quiet --platform linux/arm64 -t "$BASE_IMG" -f - "$context" <<'EOF' || { rm -rf "$context"; die "could not build $BASE_IMG"; }
FROM scratch
ADD *.pkg.tar.* /
RUN rm -f /.BUILDINFO /.CHANGELOG /.INSTALL /.MTREE /.PKGINFO && ldconfig && update-ca-trust
CMD ["/usr/bin/bash"]
EOF
  rm -rf "$context"
}

stage_repo() {
  log "building aarch64 local packages into out/h700/repo"
  # Build all packages again when the libraries change.
  local stamp="$OUT_REPO/.base"
  [[ "$(cat "$stamp" 2>/dev/null)" == "$BASE_IMG" ]] || FORCE=1
  "$ENGINE" run --rm --platform linux/arm64 \
    -v "$ROOT:/src" \
    -v "$WORK_VOL:/work" \
    -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" \
    -e FORCE="${FORCE:-0}" \
    -w /src "$BASE_IMG" bash -euo pipefail -c '
      id builder >/dev/null 2>&1 || useradd -m -u "$HOST_UID" -o builder
      mkdir -p /work/makepkg/build /work/makepkg/src /src/out/h700/repo

      # Forget the packages that no longer exist in packages/. The image gets
      # every package of this database.
      REPO_DB=out/h700/repo/romakase.db.tar.zst
      if [[ -f "$REPO_DB" ]]; then
        mapfile -t known < <(tar -tf "$REPO_DB" | sed -n "s|-[^-]*-[^-]*/\$||p")
        for name in "${known[@]}"; do
          [[ -d "packages/$name" ]] || repo-remove --quiet "$REPO_DB" "$name"
        done
      fi

      chown -R builder /work/makepkg /src/out/h700/repo

      build_as_builder() {
        local name="$1"
        su -s /bin/bash builder -c "
          set -euo pipefail
          export PKGDEST=/src/out/h700/repo
          export BUILDDIR=/work/makepkg/build
          export SRCDEST=/work/makepkg/src
          export MAKEFLAGS=\"-j\$(nproc)\"
          REPO_DB=/src/out/h700/repo/romakase.db.tar.zst
          dir=\"/src/packages/$name\"
          mapfile -t outs < <(cd \"\$dir\" && makepkg --packagelist)
          ok=1
          for f in \"\${outs[@]}\"; do
            if [[ ! -f \"\$f\" ]] || [[ -n \"\$(find -L \"\$dir\" -newer \"\$f\" -print -quit)\" ]]; then ok=0; fi
          done
          if [[ \$ok -eq 1 && \"\${FORCE:-0}\" != 1 ]]; then
            echo \"==> h700-repo: $name is up to date\"
          else
            echo \"==> h700-repo: building $name\"
            (cd \"\$dir\" && makepkg --nodeps --noconfirm --cleanbuild --clean --force)
          fi
          repo-add --remove --quiet \"\$REPO_DB\" \"\${outs[@]}\"
        "
      }

      build_as_builder romakase-configgen
      build_as_builder romakase-theme
      build_as_builder romakase-games
      build_as_builder romakase-ui
      build_as_builder libretro-mupen64plus-next
      build_as_builder libretro-dosbox-pure
      build_as_builder libretro-vice-x64
      build_as_builder libretro-puae2021
      chown -R "$HOST_UID:$HOST_GID" /src/out/h700/repo
    '
  echo "$BASE_IMG" >"$stamp"
}

stage_uboot() {
  local bin="${UBOOT_BIN:-$KERNEL_DIR/$UBOOT_NAME}"
  [[ -s "$bin" ]] || die "no $H700_RAM U-Boot at $bin; run ./scripts/build-h700.sh kernel or set UBOOT_BIN"
  cp "$bin" "$OUT/$UBOOT_NAME"
}

stage_rootfs() {
  log "building aarch64 H700 rootfs"
  [[ -f "$OUT_REPO/romakase.db.tar.zst" ]] || die "local repo missing; run ./scripts/build-h700.sh repo first"

  compgen -G "$OUT/mesa/*.pkg.tar.zst" >/dev/null || die "no Mesa in out/h700/mesa; run ./scripts/build-h700.sh mesa first"

  local f
  for f in Image dtbs lib/modules; do
    [[ -e "$KERNEL_DIR/$f" ]] || die "no $f in $KERNEL_DIR; run ./scripts/build-h700.sh kernel first"
  done

  local git_rev
  git_rev="$(git -C "$ROOT" -c safe.directory='*' describe --always --dirty 2>/dev/null || echo unknown)"
  local version="${ROMAKASE_VERSION:-h700-$(date -u +%Y.%m.%d)-$git_rev}"

  "$ENGINE" run --rm --privileged --platform linux/arm64 \
    -v "$ROOT:/src" \
    -v "$WORK_VOL:/work" \
    -v "$(realpath "$KERNEL_DIR"):/kernel:ro" \
    -e VERSION="$version" -e GIT_REV="$git_rev" \
    -w /src "$BASE_IMG" bash -euo pipefail -c '
      ROOTFS=/work/rootfs
      rm -rf --one-file-system "$ROOTFS"
      mkdir -p "$ROOTFS"

      # The files of the lock, the packages from the stage "repo" and the Mesa
      # package from the stage "mesa". No download. This Mesa needs no LLVM.
      mapfile -t files < <(
        ./scripts/h700-packages.sh list image |
          grep -vE "^(mesa|llvm-libs|lm_sensors|spirv-tools)-([0-9]+:)?[0-9]" | sed "s|^|work/h700/packages/|"
        printf "%s\n" out/h700/mesa/*.pkg.tar.zst
        tar -xOf out/h700/repo/romakase.db.tar.zst --wildcards "*/desc" |
          sed -n "/^%FILENAME%\$/{n;s|^|out/h700/repo/|;p}"
      )
      echo "==> h700-rootfs: pacstrap (${#files[@]} packages)"
      pacstrap -C config/h700/pacman.conf -c -G -M -U "$ROOTFS" "${files[@]}"

      echo "==> h700-rootfs: applying overlay-rootfs/ and overlay-h700/"
      tar -C /src/overlay-rootfs --owner=0 --group=0 --exclude=.keep -cf - . |
        tar -C "$ROOTFS" --no-overwrite-dir -xpf -
      tar -C /src/overlay-h700 --owner=0 --group=0 --exclude=.keep -cf - . |
        tar -C "$ROOTFS" --no-overwrite-dir -xpf -
      rm -f "$ROOTFS/etc/mkinitcpio.d/linux.preset"
      chmod 0750 "$ROOTFS/etc/sudoers.d"
      chmod 0440 "$ROOTFS/etc/sudoers.d/romakase"
      find "$ROOTFS/usr/local/bin" -maxdepth 1 -type f -exec chmod 0755 {} +

      # Unpack stock zstd-compressed firmware before custom-kernel overlay and
      # early-boot FILES discovery so rtw8821c_fw.bin is unpacked and SquashFS
      # solid-compresses firmware in shared blocks.
      if [[ -d "$ROOTFS/usr/lib/firmware" ]]; then
        find "$ROOTFS/usr/lib/firmware" -type f -name "*.zst" -print0 | xargs -0 -r -n 256 zstd -d -q -f --rm -T0
        while IFS= read -r -d "" ln; do
          target="$(readlink "$ln")"
          rm -f "$ln" "${ln%.zst}"
          ln -s "${target%.zst}" "${ln%.zst}"
        done < <(find "$ROOTFS/usr/lib/firmware" -type l -name "*.zst" -print0)
      fi

      echo "==> h700-rootfs: installing the H700 kernel"
      install -Dm644 /kernel/Image "$ROOTFS/boot/Image"
      mkdir -p "$ROOTFS/boot/dtbs/allwinner" "$ROOTFS/usr/lib/modules" "$ROOTFS/usr/lib/firmware"
      cp -r /kernel/dtbs/. "$ROOTFS/boot/dtbs/allwinner/"
      cp -r /kernel/lib/modules/. "$ROOTFS/usr/lib/modules/"
      if [[ -d /kernel/lib/firmware ]]; then
        cp -r /kernel/lib/firmware/. "$ROOTFS/usr/lib/firmware/"
      fi

      # Bundle early-boot panel and Wi-Fi firmware into initramfs when present
      # so built-in panel-mipi and rtw88_8821cs drivers succeed on first probe.
      fw_files=()
      shopt -s nullglob
      for fw in "$ROOTFS"/usr/lib/firmware/panels/*.panel \
                "$ROOTFS"/usr/lib/firmware/rtw88/rtw8821c_fw.bin; do
        fw_files+=("${fw#"$ROOTFS"}")
      done
      shopt -u nullglob
      if ((${#fw_files[@]})); then
        sed -i "s|^FILES=.*|FILES=(${fw_files[*]})|" "$ROOTFS/etc/mkinitcpio.conf"
      fi

      echo "Server = https://arm-stable-mirror.omarchy.org/\$arch/\$repo" >"$ROOTFS/etc/pacman.d/mirrorlist"
      ln -sf /usr/share/zoneinfo/UTC "$ROOTFS/etc/localtime"
      sed -i "s/^#\(en_US.UTF-8 UTF-8\)/\1/" "$ROOTFS/etc/locale.gen"

      rm -f "$ROOTFS/etc/os-release"
      cat >"$ROOTFS/etc/os-release" <<EOF
NAME="Romakase"
PRETTY_NAME="Romakase $VERSION"
ID=romakase
ID_LIKE=arch
VERSION_ID="$VERSION"
BUILD_ID="$VERSION"
ANSI_COLOR="38;2;255;106;77"
LOGO=romakase
HOME_URL="https://github.com/bjarneo/romakase"
EOF
      cat >"$ROOTFS/etc/romakase-release" <<EOF
ROMAKASE_VERSION=$VERSION
ROMAKASE_TARGET=h700
ROMAKASE_ARCH=aarch64
ROMAKASE_GIT=$GIT_REV
ROMAKASE_BUILD_DATE=$(date -u +%Y-%m-%dT%H:%M:%SZ)
EOF

      mount --bind "$ROOTFS" "$ROOTFS"
      arch-chroot "$ROOTFS" /bin/bash -euo pipefail <<'\''CHROOT'\''
locale-gen >/dev/null
if ! id romakase >/dev/null 2>&1; then
  useradd -M -d /home/romakase -s /bin/bash -U -G wheel,video,input,audio,render romakase
fi
usermod -p "*" romakase # no password; romakase-access sets one
[[ -f /home/romakase/.bashrc ]] || cp /etc/skel/.bashrc /home/romakase/.bashrc
chown -hR romakase:romakase /home/romakase
chmod 0755 /home/romakase

install -d -m 0700 /etc/NetworkManager/system-connections /var/lib/bluetooth /etc/ssh/host_keys
install -d -m 0700 -o romakase -g romakase /home/romakase/.ssh
install -d -m 0755 /userdata

awk '\''/^systems:/{s=1;next} s && /^[^ ]/{s=0} s && /^  [A-Za-z0-9_-]+:/{sub(/^  /,"");sub(/:.*/,"");print}'\'' \
  /usr/share/romakase/defaults.yml >/usr/share/romakase/systems.list

unpack_zst_tree() {
  local base="$1" suffix="$2" ln target
  [[ -d "$base" ]] || return 0
  find "$base" -type f -name "*$suffix" -print0 | xargs -0 -r -n 256 zstd -d -q -f --rm -T0
  while IFS= read -r -d "" ln; do
    target="$(readlink "$ln")"
    rm -f "$ln" "${ln%.zst}"
    ln -s "${target%.zst}" "${ln%.zst}"
  done < <(find "$base" -type l -name "*$suffix" -print0)
}

# Prune modules impossible on an Allwinner H700 handheld BEFORE mkinitcpio.
for d in /usr/lib/modules/*/; do
  rm -rf \
    "$d/kernel/drivers/accel" \
    "$d/kernel/drivers/infiniband" \
    "$d/kernel/drivers/iio" \
    "$d/kernel/drivers/isdn" \
    "$d/kernel/drivers/atm" \
    "$d/kernel/drivers/comedi" \
    "$d/kernel/drivers/fpga" \
    "$d/kernel/drivers/target" \
    "$d/kernel/drivers/firewire" \
    "$d/kernel/drivers/memstick" \
    "$d/kernel/drivers/nvdimm" \
    "$d/kernel/drivers/ata" \
    "$d/kernel/drivers/message" \
    "$d/kernel/drivers/md" \
    "$d/kernel/drivers/hwmon" \
    "$d/kernel/drivers/nfc" \
    "$d/kernel/drivers/edac" \
    "$d/kernel/drivers/vfio" \
    "$d/kernel/drivers/vdpa" \
    "$d/kernel/drivers/vhost" \
    "$d/kernel/drivers/nvme/target" \
    "$d/kernel/drivers/nvme/host"/nvme-{rdma,fc,tcp,fcloop}.ko* \
    "$d/kernel/drivers/block"/{rbd.ko*,drbd,rnbd,floppy.ko*} \
    "$d/kernel/drivers/scsi"/{qla2xxx,qla4xxx,qedf,qedi,bfa,lpfc,fcoe,bnx2fc,bnx2i,cxgbi,be2iscsi,csiostor,aic7xxx,aic94xx,esas2r,hpsa,isci,megaraid,mpt3sas,mpi3mr,leapraid,libfc,libsas,myrb,myrs,pm8001,pmcraid,smartpqi,aacraid,arcmsr,3w-*,elx,fnic,ibmvscsi,ipr,ips,mvsas,mvumi,pcmcia,qlogicfas*,snic,sym53c8xx_2,BusLogic,advansys,st,scsi_debug,scsi_transport_iscsi,libiscsi,iscsi_tcp}* \
    "$d/kernel/drivers/usb/serial" \
    "$d/kernel/drivers/usb/gadget"/{function,legacy} \
    "$d/kernel/sound/firewire" \
    "$d/kernel/drivers/gpu/drm"/{amd,nouveau,radeon,etnaviv,freedreno,lima,mediatek,meson,mxsfb,pl111,rockchip,tegra,tidss,vc4,v3d,virtio,vmwgfx,qxl,bochs,cirrus,mgag200,ast,hisilicon,hyperv,udl,vkms,xen} \
    "$d/kernel/drivers/net"/{wwan,can,arcnet,fddi,hamradio,hippi,plip,ppp,slip,wan,dsa,bonding,team,vxlan,geneve,macsec,ieee802154} \
    "$d/kernel/drivers/net/wireless"/{intel,ath,mediatek,marvell,intersil,atmel,admtek,cisco,microchip,morsemicro,nxp,purelifi,quantenna,rsi,silabs,st,ti,virtual,zydas} \
    "$d/kernel/drivers/net/ethernet" \
    "$d/kernel/net"/{atm,tipc,sctp,rxrpc,batman-adv,ceph,dccp,l2tp,mpls,nfc,openvswitch,rds,rose,9p,ieee802154,mac802154,smc,dlm,sunrpc,vmw_vsock} \
    "$d/kernel/fs"/{9p,btrfs,xfs,ceph,gfs2,ocfs2,bcachefs,jfs,nilfs2,orangefs,nfsd,nfs,nfs_common,lockd,dlm,afs,ubifs,zonefs,omfs,romfs,ufs,f2fs,jffs2,hfs,hfsplus,cramfs,erofs} \
    "$d/kernel/fs/smb/server"
  if [[ -d "$d/kernel/drivers/media" ]]; then
    find "$d/kernel/drivers/media" -mindepth 1 -maxdepth 1 ! -name cec ! -name mc -exec rm -rf {} +
  fi
done

unpack_zst_tree /usr/lib/modules .ko.zst
for d in /usr/lib/modules/*/; do
  depmod -a "$(basename "$d")"
done

mkinitcpio -P
rm -f /boot/initramfs-linux.img /boot/initramfs-linux-fallback.img

find /usr/lib/firmware -xtype l -delete

rm -f /usr/bin/{as,ld,ld.bfd,objdump,objcopy,readelf,nm,ar,ranlib,strip,gprof,addr2line,c++filt,elfedit,size,strings} \
  /usr/lib/libbfd-*.so /usr/lib/libopcodes-*.so /usr/lib/libctf*.so* /usr/lib/libsframe*.so*

for bin in /usr/bin/romakase-ui /usr/bin/cage /usr/bin/love /usr/bin/pipewire /usr/bin/NetworkManager /usr/bin/sshd; do
  [[ -x "$bin" ]] || continue
  if ldd "$bin" 2>&1 | grep -q "not found"; then
    echo "ERROR: missing shared library in $bin:" >&2
    ldd "$bin" | grep "not found" >&2
    exit 1
  fi
done
CHROOT
      umount "$ROOTFS"

      ln -sf ../run/systemd/resolve/stub-resolv.conf "$ROOTFS/etc/resolv.conf"
      systemctl --root="$ROOTFS" enable \
        NetworkManager.service systemd-resolved.service bluetooth.service systemd-timesyncd.service \
        romakase-firstboot-grow.service romakase-userdata-init.service \
        romakase-system-setup.service romakase-h700-hwinit.service romakase-h700-keys.service
      # The menu starts first, without a login on tty1. romakase-boot-rest.service
      # starts multi-user.target when the menu shows.
      systemctl --root="$ROOTFS" set-default romakase-boot.target
      systemctl --root="$ROOTFS" mask getty@tty1.service \
        systemd-firstboot.service sshdgenkeys.service NetworkManager-wait-online.service \
        systemd-journal-flush.service systemd-update-utmp.service \
        systemd-binfmt.service proc-sys-fs-binfmt_misc.automount \
        systemd-hibernate-clear.service systemd-repart.service \
        systemd-boot-random-seed.service systemd-random-seed.service \
        systemd-hwdb-update.service ldconfig.service \
        systemd-journal-catalog-update.service systemd-sysusers.service \
        systemd-update-done.service systemd-machine-id-commit.service \
        systemd-pcrphase.service systemd-pcrphase-sysinit.service \
        systemd-pcrmachine.service systemd-pcrproduct.service \
        systemd-pcrosseparator.service systemd-pcrnvdone.service \
        systemd-tpm2-setup.service systemd-tpm2-setup-early.service \
        mkinitcpio-generate-shutdown-ramfs.service \
        remote-fs.target archlinux-keyring-wkd-sync.timer shadow.timer
      systemctl --root="$ROOTFS" --global enable pipewire.socket pipewire-pulse.socket wireplumber.service
      : >"$ROOTFS/etc/machine-id"

      # The initramfs reads these files from the card while systemd starts.
      chroot "$ROOTFS" /bin/bash -s <scripts/h700-boot-files.sh >"$ROOTFS/usr/share/romakase/boot-files"
      [[ "$(wc -l <"$ROOTFS/usr/share/romakase/boot-files")" == 2 ]] || { echo "wrong list of boot files" >&2; exit 1; }

      rm -rf "$ROOTFS"/var/cache/pacman/pkg/* "$ROOTFS"/var/lib/pacman/sync/* \
        "$ROOTFS"/var/log/* "$ROOTFS"/tmp/* "$ROOTFS"/root/.cache \
        "$ROOTFS"/usr/share/i18n/* "$ROOTFS"/usr/lib/initcpio \
        "$ROOTFS"/usr/lib/udev/hwdb.d
      find "$ROOTFS/usr/lib" -name "*.a" -delete
      find "$ROOTFS/usr/lib"/python3.* -type d -name "__pycache__" -exec rm -rf {} + 2>/dev/null || true

      usr_ns="$(stat -c %.9Y "$ROOTFS/usr")"
      usr_ns="${usr_ns/./}"
      for d in etc var; do
        printf "# Written by build-h700.sh in the format of systemd-update-done.\nTIMESTAMP_NSEC=%s\n" \
          "$usr_ns" >"$ROOTFS/$d/.updated"
        touch -r "$ROOTFS/usr" "$ROOTFS/$d/.updated"
      done

      for f in Image initramfs-romakase.img; do
        [[ -f "$ROOTFS/boot/$f" ]] || { echo "missing /boot/$f in rootfs" >&2; exit 1; }
      done
      echo "==> h700-rootfs ready: $(du -sh --exclude=boot "$ROOTFS" | cut -f1)"
    '
}

# The release builds the OS once. Only the bootloader and active DTB differ.
stage_repack() { stage_image repack; }

stage_image() {
  log "assembling out/h700/$IMG_NAME ($H700_RAM, $H700_BOARD -> $BOARD_DTB)"
  [[ -s "$OUT/$UBOOT_NAME" ]] || die "missing out/h700/$UBOOT_NAME; run H700_RAM=$H700_RAM ./scripts/build-h700.sh uboot first"

  # An x86-64 computer assembles the image without emulation, with the tools of
  # the PC snapshot. The aarch64 build container already has the tools.
  local img_builder="$X86_BUILDER_IMG" platform=linux/amd64 snapshot
  [[ "$(uname -m)" != "aarch64" ]] || { img_builder="$BASE_IMG"; platform=linux/arm64; }
  snapshot="$(sed -nE 's|^Server = (https://archive.archlinux.org/repos/[0-9/]+)/.*|\1|p' "$ROOT/config/pacman.conf" | head -n1)"

  "$ENGINE" run --rm --privileged --platform "$platform" -e SNAPSHOT="$snapshot" \
    -v "$ROOT:/src" \
    -v "$WORK_VOL:/work" \
    -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" \
    -e BOARD_DTB="$BOARD_DTB" -e UBOOT_NAME="$UBOOT_NAME" -e IMG_NAME="$IMG_NAME" \
    -e SFS_LEVEL="${SFS_LEVEL:-19}" -e IMG_LEVEL="${IMG_LEVEL:-19}" \
    -e NO_ZST="${NO_ZST:-0}" -e MODE="${1:-image}" \
    "$img_builder" bash -euo pipefail -c '
      if [[ "$(uname -m)" == x86_64 ]]; then
        echo "Server = $SNAPSHOT/\$repo/os/\$arch" >/etc/pacman.d/mirrorlist
        pacman -Syy --noconfirm squashfs-tools dosfstools mtools >/dev/null
      fi

      ROOTFS=/work/rootfs
      OUT=/src/out/h700
      IMG="$OUT/$IMG_NAME"
      SFS="$OUT/romakase-h700.sfs"
      UBOOT="$OUT/$UBOOT_NAME"

      [[ -d "$ROOTFS/usr" ]] || { echo "no rootfs at $ROOTFS; run rootfs stage first" >&2; exit 1; }

      BOOT_START_MIB=4
      BOOT_MIB=1536
      SHARE_START_MIB=$((BOOT_START_MIB + BOOT_MIB))
      SHARE_MIB=256
      IMG_MIB=$((SHARE_START_MIB + SHARE_MIB))

      STAGE="$(mktemp -d /work/image.XXXXXX)"
      trap "rm -rf \"$STAGE\" \"$IMG.part\"" EXIT
      SOURCE_DATE_EPOCH="$(stat -c %Y "$ROOTFS/etc/romakase-release")"
      export SOURCE_DATE_EPOCH MTOOLS_SKIP_CHECK=1

      if [[ "$MODE" == repack ]]; then
        (cd "$OUT/update" && sha256sum -c SHA256SUMS)
        cmp "$ROOTFS/etc/romakase-release" "$OUT/update/romakase-release"
        cmp "$ROOTFS/boot/Image" "$OUT/update/Image"
        cmp "$ROOTFS/boot/initramfs-romakase.img" "$OUT/update/initramfs-romakase.img"
      else
        # The card reads 24 MB in one second. So the blocks are small, and the
        # files that a start reads are next to each other.
        echo "==> h700-image: mksquashfs (zstd level $SFS_LEVEL)"
        rm -f "$SFS"
        { tr " " "\n" <"$ROOTFS/usr/share/romakase/boot-files" | awk "!seen[\$0]++"
          sed "/^#/d; /^\$/d" /src/config/h700/boot-order.list
        } | awk "!seen[\$0]++ { print \$0, 32000 - NR }" >"$STAGE/sort"
        mksquashfs "$ROOTFS" "$SFS" -noappend -quiet -no-progress -no-exports \
          -comp zstd -Xcompression-level "$SFS_LEVEL" -b 128K -sort "$STAGE/sort" \
          -wildcards -e "boot/*" "var/cache/pacman/pkg/*" "var/lib/pacman/sync/*" "tmp/*" "run/*"
        echo "==> h700-image: romakase-h700.sfs: $(du -h "$SFS" | cut -f1)"

        # Update bundle
        rm -rf "$OUT/update"
        mkdir -p "$OUT/update"
        cp "$ROOTFS/boot/Image" "$ROOTFS/boot/initramfs-romakase.img" "$OUT/update/"
        ln "$SFS" "$OUT/update/romakase.sfs" 2>/dev/null || cp "$SFS" "$OUT/update/romakase.sfs"
        cp "$ROOTFS/etc/romakase-release" "$OUT/update/romakase-release"
        (cd "$OUT/update" && sha256sum Image initramfs-romakase.img romakase.sfs >SHA256SUMS)
      fi
      SFS="$OUT/update/romakase.sfs"

      # ROMAKASE FAT32 boot partition
      echo "==> h700-image: ROMAKASE FAT32 (${BOOT_MIB} MiB)"
      BOOT_IMG="$STAGE/boot.img"
      mkfs.fat -F 32 -n ROMAKASE -i "$(printf "%08X" $((SOURCE_DATE_EPOCH & 0xFFFFFFFF)))" \
        -C "$BOOT_IMG" $((BOOT_MIB * 1024)) >/dev/null

      mkdir -p "$STAGE/boot/extlinux" "$STAGE/boot/dtbs"

      # Copy all Anbernic H700 DTBs found in the kernel package
      DTB_SRC="$ROOTFS/boot/dtbs/allwinner"
      shopt -s nullglob
      dtbs=("$DTB_SRC"/sun50i-h700-anbernic-*.dtb)
      shopt -u nullglob
      if ((${#dtbs[@]})); then
        cp "${dtbs[@]}" "$STAGE/boot/dtbs/"
      fi

      [[ -s "$STAGE/boot/dtbs/$BOARD_DTB" ]] || { echo "missing device tree: $BOARD_DTB" >&2; exit 1; }

      OPTIONS="console=ttyS0,115200 console=tty1 quiet loglevel=3 rd.udev.log_level=3 systemd.show_status=auto vt.global_cursor_default=0 nowatchdog"
      cat >"$STAGE/boot/extlinux/extlinux.conf" <<EOF
TIMEOUT 1
DEFAULT romakase

LABEL romakase
  MENU LABEL Romakase
  LINUX /Image
  INITRD /initramfs-romakase.img
  FDT /dtb.img
  APPEND $OPTIONS

LABEL romakase-recovery
  MENU LABEL Romakase (Recovery)
  LINUX /Image
  INITRD /initramfs-romakase.img
  FDT /dtb.img
  APPEND $OPTIONS romakase.prev=1 romakase.nooverlay=1
EOF

      cp "$OUT/update/Image" "$OUT/update/initramfs-romakase.img" "$OUT/update/romakase-release" "$STAGE/boot/"
      mcopy -i "$BOOT_IMG" -s -p -m "$STAGE/boot/extlinux" "$STAGE/boot/dtbs" ::/
      mcopy -i "$BOOT_IMG" -p -m "$STAGE/boot/Image" "$STAGE/boot/initramfs-romakase.img" \
        "$STAGE/boot/romakase-release" ::/
      mcopy -i "$BOOT_IMG" -p -m "$STAGE/boot/dtbs/$BOARD_DTB" ::/dtb.img
      mcopy -i "$BOOT_IMG" -p -m "$SFS" ::/romakase.sfs

      # SHARE ext4 partition
      echo "==> h700-image: SHARE ext4 (${SHARE_MIB} MiB)"
      uid="$(awk -F: '\''$1 == "romakase" { print $3 ":" $4 }'\'' "$ROOTFS/etc/passwd")"
      SKEL="$STAGE/share"
      install -d -o "${uid%:*}" -g "${uid#*:}" "$SKEL" \
        "$SKEL"/{roms,bios,saves,states,screenshots,media,system} \
        "$SKEL"/system/core-options
      install -d -m 0700 -o 0 -g 0 "$SKEL"/system/{nm-connections,bluetooth,ssh}
      install -d -m 0700 -o "${uid%:*}" -g "${uid#*:}" "$SKEL"/system/ssh-user

      mkfs.ext4 -q -F -L SHARE -m 0 -T default -E "root_owner=${uid}" \
        -U "$(printf "%08x-0000-4000-8000-000000000002" $((SOURCE_DATE_EPOCH & 0xFFFFFFFF)))" \
        -d "$SKEL" "$STAGE/share.img" "${SHARE_MIB}M"

      # Assemble MBR SD card image with U-Boot SPL at 8 KiB
      echo "==> h700-image: assembling $(basename "$IMG") (${IMG_MIB} MiB, MBR + U-Boot SPL at 8 KiB)"
      rm -f "$IMG" "$IMG.part"
      truncate -s "${IMG_MIB}M" "$IMG.part"
      sfdisk --quiet "$IMG.part" <<EOF
label: dos
start=$((BOOT_START_MIB * 2048)), size=$((BOOT_MIB * 2048)), type=c, bootable
start=$((SHARE_START_MIB * 2048)), size=$((SHARE_MIB * 2048)), type=83
EOF
      dd if="$UBOOT" of="$IMG.part" bs=1024 seek=8 conv=notrunc status=none
      dd if="$BOOT_IMG" of="$IMG.part" bs=1M seek="$BOOT_START_MIB" conv=notrunc,sparse status=none
      dd if="$STAGE/share.img" of="$IMG.part" bs=1M seek="$SHARE_START_MIB" conv=notrunc,sparse status=none

      # Verify both hardware-specific inputs in the assembled image before compression.
      cmp -n "$(stat -c %s "$UBOOT")" "$IMG.part" "$UBOOT" 8192 0
      mcopy -i "$IMG.part@@$((BOOT_START_MIB * 1024 * 1024))" ::/dtb.img - | cmp - "$DTB_SRC/$BOARD_DTB"
      mv "$IMG.part" "$IMG"

      if [[ "$NO_ZST" != 1 ]]; then
        echo "==> h700-image: compressing (zstd level $IMG_LEVEL)"
        zstd -q -f -T0 "-${IMG_LEVEL}" "$IMG" -o "$IMG.zst"
        (cd "$OUT" && sha256sum "$(basename "$IMG.zst")" >"$(basename "$IMG.zst").sha256")
      fi

      chmod 0644 "$OUT"/update/* "$SFS" "$IMG"* 2>/dev/null || true
      chown -R "$HOST_UID:$HOST_GID" "$OUT"
      echo "==> h700-image: done:"
      du -h --apparent-size "$IMG"* "$SFS" | sed "s/^/    /"
    '
}

for s in "${STAGES[@]}"; do
  "stage_$s"
done
