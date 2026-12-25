# Anbernic Allwinner H700

## Choose the image by RAM type

Download the ARM64 image for your handheld's memory from the [release](https://github.com/bjarneo/romakase/releases/latest). The same model can ship with different memory chips. A panel revision does not identify the RAM.

| RAM | Image | Default board in the release |
|---|---|---|
| LPDDR4 | `romakase-h700.img.zst` | `rg35xx-pro` |
| LPDDR3 | `romakase-h700-lpddr3.img.zst` | `rg40xx-v-v2` |

Both images include the device trees below. [Flash the image](#flash-and-select-your-board-dtb) and select the board for your **model and panel** if it differs from the default. For example, an LPDDR3 RG40XX V with the v2 panel needs no extra step.

The bootloader initializes RAM before it reads `dtb.img`. Changing that file cannot switch RAM types. Both images use the same OS updates, which preserve the bootloader and device tree.

## Supported models

Each model uses a specific device tree blob in `config/h700/boards.tsv`.

| Board ID | Model | Screen | DTB file |
|---|---|---|---|
| `rg35xx-plus` | Anbernic RG35XX Plus | 4:3, 640x480 | `sun50i-h700-anbernic-rg35xx-plus.dtb` |
| `rg35xx-plus-rev6` | Anbernic RG35XX Plus rev6 panel | 4:3, 640x480 | `sun50i-h700-anbernic-rg35xx-plus-rev6-panel.dtb` |
| `rg35xx-h` | Anbernic RG35XX H | 4:3, 640x480 | `sun50i-h700-anbernic-rg35xx-h.dtb` |
| `rg35xx-h-rev6` | Anbernic RG35XX H rev6 panel | 4:3, 640x480 | `sun50i-h700-anbernic-rg35xx-h-rev6-panel.dtb` |
| `rg35xx-sp` | Anbernic RG35XX SP | 4:3, 640x480 | `sun50i-h700-anbernic-rg35xx-sp.dtb` |
| `rg35xx-sp-v2` | Anbernic RG35XX SP v2 panel | 4:3, 640x480 | `sun50i-h700-anbernic-rg35xx-sp-v2-panel.dtb` |
| `rg35xx-2024` | Anbernic RG35XX 2024 | 4:3, 640x480 | `sun50i-h700-anbernic-rg35xx-2024.dtb` |
| `rg35xx-2024-rev6` | Anbernic RG35XX 2024 rev6 panel | 4:3, 640x480 | `sun50i-h700-anbernic-rg35xx-2024-rev6-panel.dtb` |
| `rg35xx-pro` | Anbernic RG35XX Pro | 4:3, 640x480 | `sun50i-h700-anbernic-rg35xx-pro.dtb` |
| `rg40xx-h` | Anbernic RG40XX H | 4:3, 640x480 | `sun50i-h700-anbernic-rg40xx-h.dtb` |
| `rg40xx-h-v2` | Anbernic RG40XX H v2 panel | 4:3, 640x480 | `sun50i-h700-anbernic-rg40xx-h-v2-panel.dtb` |
| `rg40xx-v` | Anbernic RG40XX V | 4:3, 640x480 | `sun50i-h700-anbernic-rg40xx-v.dtb` |
| `rg40xx-v-v2` | Anbernic RG40XX V v2 panel | 4:3, 640x480 | `sun50i-h700-anbernic-rg40xx-v-v2-panel.dtb` |
| `rg28xx` | Anbernic RG28XX | 4:3, 640x480 | `sun50i-h700-anbernic-rg28xx.dtb` |
| `rg34xx` | Anbernic RG34XX | 3:2, 720x480 | `sun50i-h700-anbernic-rg34xx.dtb` |
| `rg34xx-sp` | Anbernic RG34XX SP | 3:2, 720x480 | `sun50i-h700-anbernic-rg34xx-sp.dtb` |
| `rg34xx-sp-v2` | Anbernic RG34XX SP v2 panel | 3:2, 720x480 | `sun50i-h700-anbernic-rg34xx-sp-v2-panel.dtb` |
| `rg-sp` | Anbernic RG SP | 3:2, 720x480 | `sun50i-h700-anbernic-rg-sp.dtb` |
| `rgcubexx` | Anbernic RG CubeXX | 1:1, 720x720 | `sun50i-h700-anbernic-rgcubexx.dtb` |

## Build the SD card image

You need an x86_64 computer with Docker or Podman and `linux/arm64` emulation. An `aarch64` computer works too when it can run `linux/amd64` containers, because the kernel compiles in an x86_64 container.

1. Set the RAM type and board ID independently. Local builds default to `lpddr4` and `rg35xx-plus`. For example:

```sh
H700_RAM=lpddr3 H700_BOARD=rg40xx-v-v2 ./scripts/build-h700.sh
```

The first run compiles Linux 7.2, the device trees, Trusted Firmware-A and U-Boot from source. The result stays in `out/h700/kernel/`, and later runs use it again. [`kernel/h700/README.md`](../kernel/h700/README.md) lists the patches, their origin and their licences.

2. To build only the kernel and U-Boot, run:

```sh
./scripts/build-h700-kernel.sh
```

3. To build only the graphics driver, run:

```sh
./scripts/build-h700-mesa.sh
```

The script compiles Mesa with only the Panfrost driver and without LLVM. The package stays in `out/h700/mesa/`. When `config/h700/packages.lock` gets another Mesa version, set `VERSION` and `SHA256` in the script to that version.

4. To use another kernel, pass `H700_KERNEL_DIR`:

```sh
H700_BOARD=rg40xx-h H700_KERNEL_DIR=/path/to/h700-kernel ./scripts/build-h700.sh
```

`H700_KERNEL_DIR` must contain `Image`, the selected board's file in `dtbs/`, and `lib/modules/<version>/`. Unless you set `UBOOT_BIN`, it also needs `u-boot-sunxi-with-spl.bin` for LPDDR4 or `u-boot-sunxi-with-spl-lpddr3.bin` for LPDDR3. The folder `lib/firmware/` is optional. `scripts/build-h700.sh` puts `lib/firmware/panels/*.panel` and `lib/firmware/rtw88/rtw8821c_fw.bin` into `initramfs-romakase.img`, so built-in display and Wi-Fi drivers find them.

5. To supply your own bootloader, set `UBOOT_BIN` to a binary built for the selected RAM type:

```sh
UBOOT_BIN=/path/to/u-boot-sunxi-with-spl.bin ./scripts/build-h700.sh
```

The build writes these outputs (LPDDR3 adds `-lpddr3` before `.bin` and `.img`):

- `out/h700/kernel/`
- `out/h700/u-boot-sunxi-with-spl.bin`
- `out/h700/romakase-h700.sfs`
- `out/h700/romakase-h700.img`
- `out/h700/romakase-h700.img.zst`
- `out/h700/romakase-h700.img.zst.sha256`
- `out/h700/update/`

### Update the Arch Linux ARM packages

Arch Linux ARM has no package archive. [`config/h700/packages.lock`](../config/h700/packages.lock) names each package file and its SHA-256, so each build uses the same files. The build container uses packages from the same lock.

`scripts/build-h700.sh` downloads the files to `work/h700/packages/`. The [archive of dates](https://pkgmirror.sametimetomorrow.net/aarch64/repos/) keeps about 3 months. After that time, a build needs the files in this folder or a newer lock.

To move to newer packages, choose a date from the archive:

```sh
./scripts/h700-packages.sh update 2026/12/21
```

The script checks that Arch Linux ARM signed each package, then writes the lock. Run it again after a change in `config/h700/packages.list` or in the dependencies of `packages/`.

### Release builds

`.github/workflows/release.yml` builds a release when you push a `v*` tag or start the workflow by hand. It builds the PC image and the H700 kernel on `ubuntu-latest`, and both H700 images on `ubuntu-24.04-arm`. After the first image, `H700_RAM=lpddr3 H700_BOARD=rg40xx-v-v2 ./scripts/build-h700.sh uboot repack` reuses the same root filesystem and update bundle.

## Flash and select your board DTB

1. Decompress and write your chosen image to the TF1 microSD card. This example uses LPDDR3. For LPDDR4, omit `-lpddr3` in both commands.

```sh
zstd -d out/h700/romakase-h700-lpddr3.img.zst
sudo dd if=out/h700/romakase-h700-lpddr3.img of=/dev/sdX bs=4M conv=fsync status=progress
```

2. To change the active board DTB before or after flashing, run `scripts/select-h700-board.sh`:

```sh
./scripts/select-h700-board.sh --list
./scripts/select-h700-board.sh rg35xx-h /run/media/$USER/ROMAKASE
```

You can also patch `dtb.img` directly inside the `.img` file without mounting it:

```sh
./scripts/select-h700-board.sh rg35xx-sp out/h700/romakase-h700.img
```

If you hear music but see a black or garbled screen, shut down and try the other panel entry for your model, if listed. If the handheld does not start at all, check the TF1 slot, card and RAM type before changing the panel.

## Connect over Wi-Fi

After the first flash of the microSD card, manage games, BIOS files, saves, settings, and OS updates over Wi-Fi. `romakase-webdrop.service` starts at boot, `sshd.service` starts when you set a password, and `systemd-resolved` advertises the device over mDNS as `romakase.local`.

### 1. Join your Wi-Fi network

1. Press `START` or `M` on the handheld to open the settings menu.
2. Select `Wi-Fi` to scan for networks.
3. Select your network and enter the password with the on-screen keyboard.
4. Select `Upload games` to view the QR code, the LAN IP address, and the login code.

NetworkManager saves Wi-Fi profiles in `/userdata/system/nm-connections`. Profiles persist across reboots and OS updates.

### 2. Upload games, BIOS files, and config

Scan the QR code in `Upload games` with your phone. On a computer, open `http://romakase.local` and type the login code from the screen. Drop ROMs into `/userdata/roms/`, drop firmware into `bios`, or edit `/userdata/system/romakase.conf` in the browser. `romakase-ui` watches `/userdata/roms/` with `inotify` and lists new games automatically.

### 3. Transfer files and run commands over SSH

The image has no password, and SSH is off until you set one. Press `START`, select `Remote access`, then `Password`. The user name is `romakase`, and the same password opens Web Drop. SSH host keys live in `/userdata/system/ssh`, and user keys live in `/userdata/system/ssh-user`, which mounts at `/home/romakase/.ssh`.

```sh
ssh-copy-id romakase@romakase.local
ssh romakase@romakase.local
```

Your SSH key persists across reboots and `romakase-update`. Use `scp` or any SFTP client pointed at `sftp://romakase@romakase.local/userdata` to copy games, BIOS files, saves, states, screenshots, or artwork:

```sh
scp game.sfc romakase@romakase.local:/userdata/roms/snes/
scp scph5501.bin romakase@romakase.local:/userdata/bios/
scp -r romakase@romakase.local:/userdata/saves/ ./backup-saves/
```

### 4. Update the OS over Wi-Fi

To install the newest release, press `START` and open **System update**. Select **Install**, then **Restart now**.

To do the same over SSH:

```sh
ssh romakase@romakase.local 'romakase-update --install && sudo systemctl reboot'
```

`romakase-update` checks the signature of the release, keeps the previous boot set as `*.prev`, and leaves `/userdata` untouched. It refuses to start when the battery is below 20% and the charger is not connected.

Version 0.5.2 and older do not have `--install`. On these versions, log in over SSH and install the release archive once:

```sh
mkdir -p /userdata/system/update-bundle
curl -fL https://github.com/bjarneo/romakase/releases/latest/download/romakase-h700-update.tar.zst | zstd -d | tar -xf - -C /userdata/system/update-bundle
romakase-update /userdata/system/update-bundle && rm -rf /userdata/system/update-bundle
sudo systemctl reboot
```

`scripts/build-h700.sh` writes your own update bundle to `out/h700/update/`. A build has no signature, so use `--unsigned`. This option needs the account password:

```sh
# On your computer
python3 -m http.server 8000 --directory out/h700/update

# From another terminal on your computer
ssh -t romakase@romakase.local 'romakase-update --unsigned http://<computer-ip>:8000/ && sudo systemctl reboot'
```

To push the bundle with `scp` instead of HTTP:

```sh
scp -r out/h700/update romakase@romakase.local:/userdata/system/update-bundle
ssh -t romakase@romakase.local 'romakase-update --unsigned /userdata/system/update-bundle && rm -rf /userdata/system/update-bundle && sudo systemctl reboot'
```

To return to the previous version, select **Go back to** on the **System update** page, then restart. To do this over SSH, or to list the installed boot files:

```sh
ssh romakase@romakase.local 'romakase-update --status'
ssh romakase@romakase.local 'romakase-update --rollback && sudo systemctl reboot'
```

To test a rebuilt local package in RAM without a full image build:

```sh
./scripts/build-h700.sh repo
scp out/h700/repo/romakase-ui-*.pkg.tar.* romakase@romakase.local:/tmp/
ssh -t romakase@romakase.local 'sudo pacman -U --noconfirm /tmp/romakase-ui-*.pkg.tar.* && pkill romakase-ui'
```

You still need a microSD card reader for the first flash and for `u-boot-sunxi-with-spl.bin` updates at raw offset 8 KiB. You also need a card reader for recovery if a bad kernel or DTB stops boot before Wi-Fi starts.

## Disk layout

Allwinner BROM loads U-Boot SPL from offset 8 KiB on the microSD card. GPT partition entries occupy that region, so the H700 image uses an MBR partition table instead of GPT.

| Region | Label | Size | Format | Contents |
|---|---|---|---|---|
| 0 to 4 MiB | unpartitioned | 4 MiB | raw | MBR at LBA 0 and `u-boot-sunxi-with-spl.bin` at 8 KiB |
| Partition 1 | `ROMAKASE` | 1536 MiB | FAT32 | `extlinux/extlinux.conf`, `Image`, `initramfs-romakase.img`, `dtb.img`, `dtbs/`, `romakase.sfs` |
| Partition 2 | `SHARE` | 256 MiB, grows on first boot | ext4 | `/userdata` |

## Performance defaults

`overlay-h700/etc/profile.d/romakase-h700.sh` sets `ROMAKASE_HANDHELD=1`. These defaults keep 8-bit/16-bit/32-bit consoles locked at 60 FPS (120–288 FPS uncapped) and N64 smooth with zero audio crackles on the Mali-G31 GPU and quad-core Cortex-A53 CPU.

| Setting | H700 default | Reason |
|---|---|---|
| Graphics API | OpenGL ES 3.0 | Native Panfrost GLES3 path in `romakase-ui` and `romakase-play` with zero `glFinish` stalls. |
| `shader` | `sharp` | Single-pass zero-overhead presentation on Mali-G31; `crt` and `lcd` remain available live in the Game Menu. |
| `gba.scaling` | `fit` | Fills the full width (`640×427` sharp-bilinear on 4:3 panels, exact 3× `720×480` on 3:2/1:1 panels) instead of shrinking 240×160 to a 2× `480×320` box on 640×480 displays. |
| `audio_latency` | `64` ms | Prevents audio crackles under Wayland when frame times vary, paired with Dynamic Rate Control. |
| `rewind_buffer_mb` | `32` MiB | Keeps rewind memory bounded on 1 GiB handhelds. |
| PSX renderer | `software` | Consistent frame pacing on Mali-G31; overridable via `psx.core_opt.beetle_psx_hw_renderer`. |
| N64 GLideN64 options | `320x240`, `BilinearMode=standard`, `EnableCopyColorToRDRAM=Off`, `EnableCopyDepthToRDRAM=Off`, `EnableLODEmulation=False`, `HybridFilter=False`, `MaxTxCacheSize=1500`, `FrameDuping=True` | Avoids costly per-frame Panfrost GPU→CPU readbacks and 3-point shader emulation while keeping `EnableFBEmulation=True` for accurate framebuffer effects (2–3× faster on Mali-G31: *Super Mario 64* 55→107 FPS, *Ocarina of Time* 28→91 FPS uncapped). Keep `ThreadedRenderer=False` on Panfrost. |
| CPU & GPU governors | `performance` | `romakase-h700-hwinit` locks Cortex-A53 cores (1.416 GHz) and Mali-G31 devfreq (648 MHz instead of idling at 420 MHz under `simple_ondemand`) to prevent frame-pacing dips. |
| Compressed swap (`zram`) | `512` MiB (`zstd`/`lz4`) | Zero RAM cost when idle; prevents OOM kills on 1 GiB handhelds when loading large ROMs or N64 savestates. |
| System image | `threads=percpu` | Each of the 4 cores unpacks its own SquashFS blocks, directly into the page cache. The initramfs hook uses the kernel default when a custom kernel refuses the option. |
| Shader cache | `/userdata/system/shader-cache`, 128 MB | Compiled shaders stay after a restart. The home folder is in RAM. |
| `MESA_EXTENSION_OVERRIDE` | disables `*_copy_image` | Avoids slow synchronous CPU untiling fallbacks on Mali-G31 Panfrost. |

User settings in the `START` menu, the in-game Game Menu, or `/userdata/system/romakase.conf` override the handheld defaults. To enable a shader on one system or change a core option, edit `/userdata/system/romakase.conf`:

```ini
gba.shader=lcd
psx.core_opt.beetle_psx_hw_cd_fastload=4x
```

## Fast start

The menu starts before the other parts of the system. The order is:

1. The kernel starts the initramfs. It has no `udev`, because the drivers of the card and the display are in the kernel.
2. The initramfs mounts `romakase.sfs` and `/userdata`. It also starts to read the files of `/usr/share/romakase/boot-files` into the memory.
3. systemd starts `romakase-boot.target`. This target has only `/userdata`, `seatd` and the launcher.
4. `romakase-launcher.service` starts `cage` and `romakase-ui` as the user `romakase`. There is no login on `tty1`.
5. `romakase-ui` creates the file `/run/romakase-launcher/romakase-menu` when the menu shows.
6. `romakase-boot-rest.service` sees this file and starts `multi-user.target` with the sound, Wi-Fi, Bluetooth and SSH. It starts them after 10 seconds in any case.

These parts of the build also make the start faster:

| Part | Effect |
|---|---|
| `scripts/build-h700-mesa.sh` | The graphics driver has 21 MB. The driver of Arch Linux ARM and LLVM have 214 MB. |
| `-b 128K` for `romakase.sfs` | A read of a small part of a file does not load 1 MB from the card. |
| `config/h700/boot-order.list` | The files of a start are next to each other on the card. |
| `CONFIG_CRYPTO_DEV_SUN8I_CE_TRNG` | The chip gives random numbers at once. Without it, the first program that needs one waits for 0.7 seconds. |

To see when the menu showed, in seconds after the start of the kernel, run this command over SSH:

```sh
grep 'menu on the screen' /run/romakase-launcher/cage.log
```

## Controls on H700

Anbernic H700 handhelds use Nintendo face labels: East is `A`, South is `B`, North is `X`, and West is `Y`.

- `overlay-h700/etc/profile.d/romakase-h700.sh` exports `SDL_GAMECONTROLLERCONFIG` for `H700 Gamepad` (`a:b1,b:b0,x:b3,y:b2`) and `SDL_GAMECONTROLLER_USE_BUTTON_LABELS=1`. The H700 device tree swaps the PA2/PA3 GPIOs relative to their printed labels, so hardware emits `b3` for physical `X` (North) and `b2` for physical `Y` (West), matching ROCKNIX's `gamecontrollerdb.txt`. With this mapping, each printed face button (`A`, `B`, `X`, `Y`) maps 1:1 in `romakase-ui`, the in-game Game Menu, all LÖVE 2D games, and libretro cores.
- `romakase-play` detects Nintendo-labeled controllers (H700, Switch Pro, Joy-Con) and maps them to RetroPad by physical diamond position so `A`, `B`, `X`, and `Y` match Nintendo consoles both by label and by position while Xbox and PlayStation controllers keep standard positional mapping.
- In game search, type with the on-screen keyboard, press `X` to delete, `Y` or `Up` from the top key row to jump to results, `SELECT` to switch between one system and all systems, and `A` on a result to launch the game.
- Both `START` and the dedicated `M` menu button open and close the settings overlay in `romakase-ui`.
- In games, press `M` (or hold `SELECT + B`) to open the native RomakaseOS Game Menu, or hold `SELECT` and press `START` to quit, `R1` to save state, and `L1` to load state.
- In `chicken.love`, press `START` or `L1` to pause, and hold `SELECT + START` or `M + START` to quit back to `romakase-ui`.

## Emulation & Panfrost GLES 3.1 notes

Building or debugging hardware-accelerated cores (especially N64) on Mali-G31 Panfrost surfaced a few important platform details that RomakaseOS handles automatically:

- **N64 (`mupen64plus-next`) custom ARM64 GLES 3.0 build (`packages/libretro-mupen64plus-next/PKGBUILD`):** Built with `WITH_DYNAREC=aarch64 FORCE_GLES3=1` for Cortex-A53. Upstream `GLideN64` has an EGL/GLES 3.1 bug in `opengl_GLInfo.cpp` that overwrites `ptrDrawRangeElementsBaseVertex` with raw `eglGetProcAddress("glDrawRangeElementsBaseVertexEXT")`, bypassing `glsm`'s lazy `bindFBO(GL_FRAMEBUFFER)` wrapper on Mali-G31 (OpenGL ES 3.1). Our PKGBUILD patches `opengl_GLInfo.cpp` and `libretro-common/glsm/glsm.c` so `glsm` stays in the draw path.
- **OpenGL `GL_ARRAY_BUFFER` isolation for `glsm` cores:** `GL_ARRAY_BUFFER` is global GL state rather than VAO state. `CoreVideo` and `GlRenderer` explicitly unbind `GL_ARRAY_BUFFER` (`0`) after VAO/quad setup and save/restore `GL_TEXTURE_BINDING_2D`, `GL_SAMPLER_BINDING`, `GL_ARRAY_BUFFER_BINDING`, and `GL_ELEMENT_ARRAY_BUFFER_BINDING` around HW-render cores. Without unbinding `GL_ARRAY_BUFFER`, `GLideN64`'s `UnbufferedDrawer` passes CPU pointers to `glVertexAttribPointer` while the frontend VBO is bound, causing all-black frames and Panfrost `JOB_BUS_FAULT` GPU page faults.
- **Legacy RetroArch savestates (`#RZIPv1#`):** Users bringing an existing `/userdata/states` directory from RetroArch/Batocera/ROCKNIX often have chunked zlib `#RZIPv\x01#` compressed savestates. `romakase-play` transparently decompresses `#RZIPv1#` savestates before calling `retro_unserialize()`, validates raw `"M64+SAVE"` headers for `mupen64plus_next` (which otherwise deadlocks inside `retro_unserialize()` on invalid data), and cleanly skips corrupt or unsupported compressed states instead of hanging.
- **Empty ROM stubs:** `romakase-ui` skips 0-byte ROM files during library scans so truncated/placeholder files on transferred SD cards do not clutter menus or fail on launch.

## Hardware notes

- **Display and compositor:** The Mali-G31 GPU uses Mesa Panfrost with OpenGL ES 3.1. RomakaseOS runs both `romakase-ui` and `romakase-play` natively on OpenGL ES 3.0 under `cage`.
- **Gamepad driver:** `overlay-h700/etc/modules-load.d/romakase-h700.conf` loads `rocknix-singleadc-joypad` at boot. The kernel build compiles this driver from the ROCKNIX source.
- **Audio:** `romakase-h700-hwinit.service` unmutes the Allwinner H616 `sun4i-codec` mixer at boot, setting `DAC` and `Line Out` to 100% and turning `Speaker` on.
- **Volume keys:** `romakase-h700-keys.service` maps hardware Volume Up and Volume Down buttons to PipeWire volume. After each press it writes the level to `/run/romakase-volume`. `romakase-ui` and `romakase-play` read that file and show the level on screen. The built-in LÖVE games do not show the level.
- **Wi-Fi:** `romakase-h700-hwinit.service` rebinds unbound RTL8821CS SDIO devices to `rtw88_8821cs` when the initial probe fails on boot.
- **Kernel:** RomakaseOS builds Linux 7.2 with the H700 patches of ROCKNIX for the display engine, the panels, the joypad, the battery and suspend. The stock Arch Linux ARM kernel does not drive the panels of all models.
- **Updates:** `romakase-update` detects `extlinux/extlinux.conf` and updates `Image`, `initramfs-romakase.img`, and `romakase.sfs` as one set (keeping `.prev` bootable via the Recovery entry without touching `/userdata`).
