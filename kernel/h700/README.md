# Kernel and U-Boot for the H700 handhelds

This folder holds the inputs of the H700 kernel, the device trees, Trusted
Firmware-A and U-Boot. To build them, run:

```sh
./scripts/build-h700-kernel.sh
```

The script needs an x86_64 computer with Docker or Podman. It downloads the
source archives from `sources.tsv`, checks their SHA-256 values, applies the
patches and compiles in an Arch Linux container. The container uses the
snapshot date of `config/pacman.conf`. The result is in `out/h700/kernel/`:

| File | Contents |
|---|---|
| `Image` | Linux 7.2 with the built-in Wi-Fi, Bluetooth and panel files |
| `dtbs/` | one device tree for each board in `config/h700/boards.tsv` |
| `lib/modules/` | the modules and the joypad driver |
| `lib/firmware/` | the files that are also built into `Image` |
| `u-boot-sunxi-with-spl.bin` | U-Boot 2026.01 with LPDDR4/LPDDR3 detection and Trusted Firmware-A 2.12.0 |
| `kernel.config` | the complete kernel configuration |

The script does nothing when no input changed. `./scripts/build-h700.sh` runs
it as the stage `kernel`. Two builds of the same input give the same files.

## Origin

Most files come from [ROCKNIX](https://github.com/ROCKNIX/distribution),
release `20261202`, commit `1f458414f03e0ae6ce946c742f1580d1421c93b8`. The files
have no changes, except where the table says so.

| Path | Origin in the ROCKNIX repository, below `projects/ROCKNIX/` |
|---|---|
| `config` | `devices/H700/linux/linux.aarch64.conf` |
| `dts/` | `devices/H700/linux/dts/` |
| `patches/linux/1-mainline/` | `packages/linux/patches/mainline/` |
| `patches/linux/2-7.2/` | `packages/linux/patches/7.2/`, only the patch for the initramfs message |
| `patches/linux/3-h700/` except `0902` | `devices/H700/patches/linux/` |
| `patches/tf-a/` | `packages/tools/atf/patches/H700/`, without the patch for the ROCKNIX compiler setup |
| `patches/u-boot/0001`, `0002` | `devices/H700/packages/u-boot-DDR3/patches/` |
| `u-boot/` | `devices/H700/packages/u-boot-DDR3/` and `u-boot-DDR4/` |
| `firmware/panels/` | `packages/linux-firmware/kernel-firmware/extra-firmware/panels/` |

The other patches for Linux 7.2 in ROCKNIX change only Qualcomm drivers and
`tools/perf`. The H700 configuration contains none of them.

RomakaseOS adds:

- `config.romakase` changes the configuration. The script merges it last, and
  stops when the final configuration does not contain one of its lines.
- `patches/u-boot/0003-pylibfdt-use-the-python-3-names.patch` lets U-Boot compile with
  SWIG 4.4.
- The `0902` Linux and `0004` U-Boot patches allow the shared device trees to
  preserve the RAM voltage set by SPL: 1.1 V for LPDDR4 or 1.2 V for LPDDR3.
- After building both suspend stubs, the script applies the [U-Boot memory
  readback check](https://github.com/u-boot/u-boot/commit/c47b636737366d9bc017b915ca6fcbcce8706e6e)
  and [TetsuOS's H616 detection patch](https://github.com/iDentitY4/TetsuOS/pull/12).
  Cold boot uses the same timings as the two stubs. `patches/spl/` stops the
  boot on power or memory errors after the initial probe. Only failure to
  train LPDDR4 at full width triggers an LPDDR3 attempt.

`sources.tsv` lists every download with its SHA-256 value and address.

## Licences

| Part | Licence |
|---|---|
| Linux, its patches, `config*`, `dts/` | GPL-2.0, see `COPYING` |
| joypad driver of ROCKNIX | GPL-2.0-or-later |
| U-Boot, its patches and `u-boot/` | GPL-2.0-or-later |
| Trusted Firmware-A and its patch | BSD-3-Clause |
| suspend stub, which Trusted Firmware-A contains | GPL-2.0-or-later |
| `firmware/panels/` | from the ROCKNIX repository, GPL-2.0 |
| Realtek Wi-Fi and Bluetooth firmware | see `WHENCE` in linux-firmware |
| wireless-regdb | ISC |

## Update the patches

1. Select a ROCKNIX release and copy the files from the paths above.
2. Change the versions, addresses and SHA-256 values in `sources.tsv`. Change the
   file names in `scripts/build-h700-kernel.sh`.
3. Write the new release and commit in this file.
4. Run `./scripts/build-h700-kernel.sh`. It stops when a patch does not apply, when
   a configuration line is lost, or when a board has no device tree.
5. Test the image on a handheld before you publish it.
