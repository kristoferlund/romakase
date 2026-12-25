#!/usr/bin/env bash
#
# Test romakase-update in a container: valid updates, attacks and failures.
# The test uses its own key, a small FAT32 image and a local web server.
#
# Usage: ./scripts/test-update.sh
#
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/test-lib.sh"

pacman -Sy --noconfirm --needed openssh dosfstools mtools python >/dev/null 2>&1

BOOT=/run/romakase/boot

# --- A small device ---------------------------------------------------------

useradd -m -G wheel romakase
install -d -o romakase -g romakase /userdata /userdata/system
install -Dm755 -t /usr/local/bin /src/overlay-rootfs/usr/local/bin/romakase-update
install -Dm440 /src/overlay-rootfs/etc/sudoers.d/romakase /etc/sudoers.d/romakase
visudo -cq || { echo "FAIL  sudoers"; exit 1; }

# /dev has only the loop devices from the start of the container.
for i in {0..31}; do [[ -b "/dev/loop$i" ]] || mknod "/dev/loop$i" b 7 "$i"; done

mkdir -p "$BOOT" /keys
ssh-keygen -q -t ed25519 -N '' -C test -f /keys/good
ssh-keygen -q -t ed25519 -N '' -C test -f /keys/other
signers() { printf 'romakase-update namespaces="romakase-update" %s\n' "$(cut -d' ' -f1,2 "$1.pub")"; }
mkdir -p /usr/share/romakase
signers /keys/good >/usr/share/romakase/update-signers
signers /keys/other >/keys/other-signers

release() { # version, target, date
  printf 'ROMAKASE_VERSION=%s\nROMAKASE_TARGET=%s\nROMAKASE_BUILD_DATE=%s\n' "$1" "$2" "$3"
}
reset_device() {
  local target="${1:-x86_64}" kernel=vmlinuz-linux
  mountpoint -q "$BOOT" && umount "$BOOT"
  truncate -s 0 /boot.img
  truncate -s 48M /boot.img
  mkfs.fat -F 32 -n ROMAKASE /boot.img >/dev/null 2>&1
  mount -o loop,rw /boot.img "$BOOT"
  if [[ "$target" == h700 ]]; then
    kernel=Image
    mkdir -p "$BOOT/extlinux" "$BOOT/dtbs"
    echo "default panel" >"$BOOT/dtb.img"
    echo "RG40XX V v2 panel" >"$BOOT/dtbs/sun50i-h700-anbernic-rg40xx-v-v2-panel.dtb"
    cat >"$BOOT/extlinux/extlinux.conf" <<'EOF'
LABEL romakase
  LINUX /Image
  INITRD /initramfs-romakase.img
  FDT /dtb.img
  APPEND quiet nowatchdog
EOF
    # Select a panel in a raw image before using its FAT partition for the update.
    umount "$BOOT"
    dd if=/boot.img of=/handheld.img bs=1M seek=4 status=none
    /src/scripts/select-h700-board.sh rg40xx-v-v2 /handheld.img </dev/null
    mount -o loop,rw,offset=4194304 /handheld.img "$BOOT"
  else
    mkdir -p "$BOOT/loader/entries"
    echo 'options quiet' >"$BOOT/loader/entries/romakase.conf"
  fi
  for f in "$kernel" initramfs-romakase.img romakase.sfs; do echo "old $f" >"$BOOT/$f"; done
  release v1.0.0 "$target" 2026-01-01T00:00:00Z | tee "$BOOT/romakase-release" >/etc/romakase-release
  mount -o remount,ro "$BOOT"
  rm -rf /userdata/system/.update
}
bundle() { # folder, version, target, date
  local kernel=vmlinuz-linux
  [[ "$3" == h700 ]] && kernel=Image
  mkdir -p "$1"
  echo "new kernel $2" >"$1/$kernel"
  echo "new initramfs $2" >"$1/initramfs-romakase.img"
  head -c 6000000 /dev/urandom >"$1/romakase.sfs"
  release "$2" "$3" "$4" >"$1/romakase-release"
  (cd "$1" && sha256sum "$kernel" initramfs-romakase.img romakase.sfs >SHA256SUMS)
  chmod -R a+rX "$1"
}
sign() { ROMAKASE_SIGNERS=/usr/share/romakase/update-signers ROMAKASE_SIGNING_KEY=/keys/good /src/scripts/sign-update.sh "$@" >/dev/null; }

mkdir /srv/www
bundle /srv/www/new v2.0.0 x86_64 2026-06-01T00:00:00Z && sign /srv/www/new
bundle /srv/www/old v0.9.0 x86_64 2025-06-01T00:00:00Z && sign /srv/www/old
bundle /srv/www/plain v2.1.0 x86_64 2026-06-02T00:00:00Z
bundle /srv/www/handheld v2.0.0 h700 2026-06-01T00:00:00Z
sign /srv/www/handheld h700-
for f in Image initramfs-romakase.img romakase.sfs romakase-release; do
  mv "/srv/www/handheld/$f" "/srv/www/handheld/h700-$f"
done
cp -r /srv/www/new /srv/www/changed-file && printf x | dd of=/srv/www/changed-file/romakase.sfs seek=3000000 bs=1 conv=notrunc status=none
cp -r /srv/www/new /srv/www/swapped && printf 'bad kernel v2.0.0\n' >/srv/www/swapped/vmlinuz-linux
cp -r /srv/www/new /srv/www/changed-manifest &&
  sed -i 's/^version .*/version v9.9.9/' /srv/www/changed-manifest/romakase-update-x86_64.manifest
cp -r /srv/www/plain /srv/www/other-key &&
  ROMAKASE_SIGNERS=/keys/other-signers ROMAKASE_SIGNING_KEY=/keys/other /src/scripts/sign-update.sh /srv/www/other-key >/dev/null
# The right key, but a signature for another purpose.
cp -r /srv/www/plain /srv/www/namespace && sign /srv/www/namespace &&
  rm /srv/www/namespace/*.sig && ssh-keygen -q -Y sign -f /keys/good -n file /srv/www/namespace/romakase-update-x86_64.manifest
mkdir /srv/www/release && cp /srv/www/new/* /srv/www/release/ && sign /srv/www/release pc- &&
  for f in vmlinuz-linux initramfs-romakase.img romakase.sfs romakase-release; do mv "/srv/www/release/$f" "/srv/www/release/pc-$f"; done
chmod -R a+rX /srv/www

# A web server that can continue a file. /cut/ stops the first request in the middle.
cat >/tmp/server.py <<'PY'
import http.server, os, re
cut = set()
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        path = self.path
        broken = path.startswith("/cut/")
        if broken: path = path.replace("/cut/", "/new/", 1)
        if not re.fullmatch(r"/[A-Za-z0-9._/-]+", path) or not os.path.isfile("/srv/www" + path):
            self.send_error(404); return
        data = open("/srv/www" + path, "rb").read()
        start = 0
        m = re.match(r"bytes=(\d+)-", self.headers.get("Range", ""))
        if m:
            start = int(m.group(1)); self.send_response(206)
            self.send_header("Content-Range", f"bytes {start}-{len(data)-1}/{len(data)}")
        else:
            self.send_response(200)
        body = data[start:]
        self.send_header("Content-Length", str(len(body))); self.end_headers()
        if broken and path.endswith(".sfs") and path not in cut:
            cut.add(path); self.wfile.write(body[:2000000]); self.wfile.flush(); self.connection.close(); return
        self.wfile.write(body)
http.server.ThreadingHTTPServer(("127.0.0.1", 8000), H).serve_forever()
PY
python -I /tmp/server.py 2>/dev/null &
server=$!
trap 'kill $server; umount "$BOOT"' EXIT
sleep 1
W=http://127.0.0.1:8000

# --- Valid updates ----------------------------------------------------------

reset_device
expect "check finds a newer release" pass "v2.0.0 is available" romakase-update --check "$W/new"
expect "check prints lines for the launcher" pass "state available" romakase-update --check "$W/new" --porcelain
expect "check does not offer an older release" pass "v1.0.0 is the newest" romakase-update --check "$W/old"
expect "check needs no root" pass "v2.0.0 is available" setpriv --no-new-privs romakase-update --check "$W/new"

expect "install from a web server" pass "v2.0.0 is installed" romakase-update "$W/new"
same "the new kernel is current" "$BOOT/vmlinuz-linux" "new kernel v2.0.0"
same "the old kernel is .prev" "$BOOT/vmlinuz-linux.prev" "old vmlinuz-linux"
if grep -q 'linux   /vmlinuz-linux.prev' "$BOOT/loader/entries/romakase-recovery.conf"; then ok "Recovery starts the .prev set"; else bad "Recovery starts the .prev set"; fi
if findmnt -no OPTIONS "$BOOT" | grep -q '^ro'; then ok "ROMAKASE is read-only again"; else bad "ROMAKASE is read-only again"; fi
if [[ ! -e /userdata/system/.update ]]; then ok "the download folder is gone"; else bad "the download folder is gone"; fi
expect "check asks for a restart" pass "Restart to use it" romakase-update --check "$W/new"
expect "the same version does not install twice" fail "already installed" romakase-update "$W/new"
expect "roll back" pass "rolled back" romakase-update --rollback
same "the old kernel is current again" "$BOOT/vmlinuz-linux" "old vmlinuz-linux"

check_handheld() {
  local conf="$BOOT/extlinux/extlinux.conf"
  same "H700 $1 preserves the selected panel" "$BOOT/dtb.img" "RG40XX V v2 panel"
  if [[ "$(grep -c '^  FDT /dtb.img$' "$conf")" == 2 ]] &&
    grep -qxF '  LINUX /Image' "$conf" &&
    grep -qxF '  LINUX /Image.prev' "$conf" &&
    grep -qxF '  INITRD /initramfs-romakase.img.prev' "$conf" &&
    grep -qxF '  APPEND quiet nowatchdog romakase.prev=1 romakase.nooverlay=1' "$conf"; then
    ok "H700 $1 keeps working extlinux and recovery entries"
  else
    cat "$conf" >/tmp/out
    bad "H700 $1 keeps working extlinux and recovery entries"
  fi
}
reset_device h700
expect "install prefixed H700 release" pass "v2.0.0 is installed" romakase-update "$W/handheld"
same "H700 starts the new kernel" "$BOOT/Image" "new kernel v2.0.0"
same "H700 keeps the old kernel" "$BOOT/Image.prev" "old Image"
check_handheld install
expect "roll back H700" pass "rolled back" romakase-update --rollback
same "H700 restores the old kernel" "$BOOT/Image" "old Image"
same "H700 can recover the new kernel" "$BOOT/Image.prev" "new kernel v2.0.0"
check_handheld rollback

reset_device
expect "install from a folder" pass "v2.0.0 is installed" romakase-update /srv/www/new
reset_device
expect "install with a file prefix" pass "v2.0.0 is installed" romakase-update "$W/release"
reset_device
echo "system.update.url=$W/new" >/userdata/system/romakase.conf
expect "install from the address in romakase.conf" pass "done v2.0.0" sudo -n romakase-update --install --porcelain
rm /userdata/system/romakase.conf
reset_device
expect "continue a download after a broken connection" pass "v2.0.0 is installed" romakase-update "$W/cut"

# The running system reads romakase.sfs through a loop device. An install must not
# delete this file, because FAT then loses its space.
reset_device
loop="$(losetup -f)"
losetup -r "$loop" "$BOOT/romakase.sfs"
expect "install while the system runs" pass "v2.0.0 is installed" romakase-update "$W/new"
if romakase-update --unsigned "$W/plain" >/tmp/out 2>&1; then ok "install again without a restart"; else bad "install again without a restart"; fi
same "the second install is current" "$BOOT/vmlinuz-linux" "new kernel v2.1.0"
same "the running kernel stays .prev" "$BOOT/vmlinuz-linux.prev" "old vmlinuz-linux"
same "the running system stays .prev" "$BOOT/romakase.sfs.prev" "old romakase.sfs"
if grep -q 'linux   /vmlinuz-linux.prev' "$BOOT/loader/entries/romakase-recovery.conf"; then ok "Recovery starts the running system"; else bad "Recovery starts the running system"; fi
# The device stops while the file is still in use.
sync
cp /boot.img /stopped.img
if fsck.fat -n /stopped.img >/tmp/out 2>&1; then ok "no lost space on ROMAKASE"; else bad "no lost space on ROMAKASE"; fi
losetup -d "$loop"

# --- Attacks and failures ---------------------------------------------------

reset_device
expect "refuse a changed file" fail "is damaged" romakase-update /srv/www/changed-file
expect "refuse a changed file from the web" fail "is damaged" romakase-update "$W/swapped"
expect "refuse a changed manifest" fail "signature of the update is not valid" romakase-update "$W/changed-manifest"
expect "refuse an unknown key" fail "signature of the update is not valid" romakase-update "$W/other-key"
expect "refuse a signature for another purpose" fail "signature of the update is not valid" romakase-update "$W/namespace"
expect "refuse an update without a signature" fail "no signed release" romakase-update "$W/plain"
expect "refuse an older release" fail "older than the installed" romakase-update "$W/old"
expect "refuse an update for a handheld" fail "no signed release" romakase-update "$W/handheld"
expect "say when there is no connection" fail "error no connection to the update server" \
  romakase-update --check --porcelain http://127.0.0.1:9
expect "--unsigned needs the password" fail "password is required" sudo -n romakase-update --unsigned "$W/plain"
expect "--allow-older needs the password" fail "password is required" sudo -n romakase-update --allow-older "$W/old"
expect "an option after the address needs the password" fail "password is required" sudo -n romakase-update "$W/plain" --unsigned
expect "text after the address needs the password" fail "password is required" sudo -n romakase-update "$W/new --unsigned"
same "the kernel did not change" "$BOOT/vmlinuz-linux" "old vmlinuz-linux"
expect "the launcher can start the update service" fail "not been booted with systemd" \
  sudo -n /usr/bin/systemctl start romakase-update.service
expect "another service needs the password" fail "password is required" sudo -n /usr/bin/systemctl start sshd.service

# A program of the launcher user replaces the download folder and the files.
echo secret >/root/secret && chmod 600 /root/secret
runuser -u romakase -- bash -c 'mkdir -p /userdata/system/.update; echo 2026-06-01T00:00:00Z >/userdata/system/.update/.release
  ln -s /etc/shadow /userdata/system/.update/romakase.sfs; ln -s /root/secret /userdata/system/.update/vmlinuz-linux'
before="$(sha256sum </etc/shadow)"
expect "links in the download folder do not stop the update" pass "v2.0.0 is installed" romakase-update "$W/new"
if [[ "$(sha256sum </etc/shadow)" == "$before" ]]; then ok "/etc/shadow did not change"; else bad "/etc/shadow did not change"; fi
if grep -rqs secret "$BOOT"; then bad "no root file on ROMAKASE"; else ok "no root file on ROMAKASE"; fi

# The power button stops the update at different moments. The boot files must stay one complete set.
one_set() { [[ "$(cat "$BOOT"/{vmlinuz-linux,initramfs-romakase.img} | sha256sum)" == "$1" && "$(sha256sum <"$BOOT/romakase.sfs")" == "$2" ]]; }
reset_device
old_boot="$(cat "$BOOT"/{vmlinuz-linux,initramfs-romakase.img} | sha256sum)" old_root="$(sha256sum <"$BOOT/romakase.sfs")"
new_boot="$(cat /srv/www/new/{vmlinuz-linux,initramfs-romakase.img} | sha256sum)" new_root="$(sha256sum </srv/www/new/romakase.sfs)"
mixed=0 stopped=0
for delay in 0.2 0.3 0.4 0.45 0.5 0.55 0.6 0.65 0.7 0.75 0.8 0.9 1.0 1.2; do
  reset_device
  setsid romakase-update /srv/www/new >/tmp/out 2>&1 &
  sleep "$delay"
  kill -TERM -- "-$!" 2>/dev/null && stopped=$((stopped + 1))
  wait $! || true
  one_set "$old_boot" "$old_root" || one_set "$new_boot" "$new_root" || mixed=$((mixed + 1))
done
echo "stopped $stopped times, $mixed mixed sets" >/tmp/out
if ((stopped > 3 && mixed == 0)); then ok "a stop leaves one complete set"; else bad "a stop leaves one complete set"; fi
expect "an update after a stop" pass "v2.0.0" romakase-update "$W/new"

# --- Options for own builds -------------------------------------------------

reset_device
if romakase-update --unsigned "$W/plain" >/tmp/out 2>&1; then ok "root can install an unsigned build"; else bad "root can install an unsigned build"; fi
same "the unsigned kernel is current" "$BOOT/vmlinuz-linux" "new kernel v2.1.0"
if romakase-update --allow-older /srv/www/old >/tmp/out 2>&1; then ok "root can install an older release"; else bad "root can install an older release"; fi

finish
