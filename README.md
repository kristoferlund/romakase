<p align="center">
  <img alt="RomakaseOS" src="packages/romakase-theme/branding/romakase-logo.png" width="560">
</p>

<p align="center"><b>An immutable retro gaming OS for PCs and Anbernic H700 handhelds.</b></p>

<p align="center">
  <a href="docs/romakase.mp4?raw=1">Watch the 60-second promo</a> ·
  <a href="https://bjarneo.github.io/romakase/">Website</a> ·
  <a href="https://github.com/bjarneo/romakase/releases/latest">Latest release</a> ·
  <a href="https://x.com/iamdothash">@iamdothash on X</a>
</p>

RomakaseOS turns PCs and handhelds into games consoles. The PC build needs
an x86_64 computer with UEFI firmware. The
[Anbernic H700 build](docs/anbernic-h700.md) supports the RG35XX Pro and
other listed handhelds. Both builds use Arch Linux packages and boot
straight into `romakase-ui`, a native C++20 SDL2 and OpenGL game browser
paired with `romakase-play`, the built-in libretro game runner.
There is no desktop. A short introduction runs at the first start.

The system is immutable. This means the operating system files are read-only
and the same on every boot. Your games, saves and settings live on a separate
partition that the system never replaces.

RomakaseOS follows the "omakase" idea from [Omarchy](https://omarchy.org):
the project picks good defaults for shaders, scaling, hotkeys and theme, so
you do not have to. You can still change every default in one text file.

## Screenshots

Both images are captures from `romakase-ui`.

<p align="center">
  <img alt="System view: pick a console" src="docs/screenshots/system-view.png" width="800">
  <br><em>System view: pick a system.</em>
</p>

<p align="center">
  <img alt="Gamelist view: pick a game" src="docs/screenshots/gamelist-view.png" width="800">
  <br><em>Gamelist view: pick a game.</em>
</p>

## Contents

- [Quick start](#quick-start)
- [Supported systems](#supported-systems)
- [Controls](#controls)
- [Phone gamepad](#phone-gamepad)
- [Community](#community)
- [Profiles](#profiles)
- [Kids mode](#kids-mode)
- [Look and feel](#look-and-feel)
- [Settings](#settings)
- [How it works](#how-it-works)
- [Build from source](#build-from-source)
- [Anbernic Allwinner H700](docs/anbernic-h700.md)
- [Test in QEMU](#test-in-qemu)
- [Repository layout](#repository-layout)
- [Credits and licences](#credits-and-licences)

## Quick start

For a handheld, follow the [Anbernic H700 microSD instructions](docs/anbernic-h700.md).
The steps below apply to PCs.

You need:

- An x86_64 PC that boots in UEFI mode.
- A USB stick, SSD or other drive of at least 1794 MiB. RomakaseOS erases it.
- Your own games (ROM files) and, for some systems, BIOS files.

> **RomakaseOS never ships commercial ROMs or BIOS files.** Use games you own, or
> free homebrew games. RomakaseOS ships its own original MIT-licensed retro games
> in the **Romakase** section so you can play on first boot.

### 1. Download

Download `romakase-x86_64.img.zst` from the
[latest release](https://github.com/bjarneo/romakase/releases/latest).
The file is a raw disk image compressed with zstd.

### 2. Flash

**Option A: command line (Linux).**

> **Warning:** `dd` overwrites the target drive without asking. Pick the wrong
> device and you lose the data on it. Run `lsblk` first and check the device
> name and size twice. `/dev/sdX` below is a placeholder.

```sh
zstd -d romakase-x86_64.img.zst          # writes romakase-x86_64.img
lsblk                                    # find your target drive
sudo dd if=romakase-x86_64.img of=/dev/sdX bs=4M conv=fsync status=progress
```

**Option B: a graphical tool.** Use
[Impression](https://apps.gnome.org/Impression/) or
[balenaEtcher](https://etcher.balena.io/). If your tool does not read `.zst`
files, decompress the image first with `zstd -d`.

### 3. Boot

1. Plug the drive into the PC.
2. Select the drive in the UEFI boot menu.
3. It boots straight into **RomakaseOS** (hold `Space` during startup to open
   the boot menu and pick **Romakase (Recovery)**).

On the first boot, RomakaseOS grows its data partition to fill the drive. It
also creates one ROM folder for each supported system. Then `romakase-ui`
starts.

A short introduction shows the buttons, the colour schemes, the upload of games
and [kids mode](#kids-mode). Press `START` to skip it. It runs one time. To see
it again, remove the line `ui.welcome=done` from
[`romakase.conf`](#settings) and restart.

#### Install on the internal drive

The steps above run RomakaseOS from the USB stick. To install it on the internal
drive of a laptop or PC, use the installer ISO. Download
`romakase-installer-x86_64.iso` from the
[latest release](https://github.com/bjarneo/romakase/releases/latest). If the
release has no ISO, [build it](#build-the-installer-iso).

> **Warning:** The installer erases the full drive that you choose. This includes
> Windows, Linux and all files on that drive.

1. Write the ISO file to a USB stick of 1 GB or more. Replace `/dev/sdX` with the
   stick that `lsblk` shows.

   ```sh
   sudo dd if=romakase-installer-x86_64.iso of=/dev/sdX bs=4M conv=fsync status=progress
   ```

2. Turn off Secure Boot in the firmware settings of the laptop. RomakaseOS has no
   signed boot loader.
3. Start the laptop from the stick.
4. Select a drive and press `Enter`, or A on a gamepad.
5. Hold `Enter` for about one second. A short press does not start the installation.

The laptop restarts into RomakaseOS when the installation is complete. You can
remove the stick when the screen shows **Ready to play**.

The installer reads and checks the full system before it erases the drive. If the
stick is damaged, the drive does not change. If the installer finds no drive, set
the storage mode to AHCI in the firmware settings.

#### Network

The PC host name is `romakase`, and mDNS advertises it as `romakase.local`.
Ethernet needs no settings. To use Wi-Fi, see [Settings](#settings).

### 4. Add games

Put each game in the folder for its system: `/userdata/roms/<system>/`.
The folder names are in [Supported systems](#supported-systems). For example,
SNES games go in `/userdata/roms/snes/`.

`/userdata` is the data partition, also called SHARE. You can reach it in
three ways:

| Method | How |
|---|---|
| Web Drop | Press `START`, open `Games`, select `Upload games` and scan the QR code with a phone. On a computer, open `http://romakase.local`, type the login code from the screen and drag files in. |
| SSH and SCP | [Set a password](#login-and-security), then run `scp game.sfc romakase@romakase.local:/userdata/roms/snes/`. |
| Mount the partition | Connect the drive to a Linux computer and mount the ext4 partition labelled `SHARE`. Copy files into `roms/<system>/`. Boot RomakaseOS once first, so SHARE has grown and the folders exist. |

`romakase-ui` watches `/userdata/roms/` with `inotify`, so new games appear
automatically after you copy them. Empty systems stay hidden until they
contain games.

### 5. Add BIOS files

Some systems need BIOS (firmware) files. Put them in `/userdata/bios/`. For
example, PlayStation uses a file such as `scph5501.bin`. `romakase-play`
passes this directory to every libretro core.

### Login and security

The image has no password. You set your own on the device.

| | |
|---|---|
| User | `romakase` |
| Password | none until you set one |
| SSH | starts when you set a password or add an SSH key, root login off |
| Web Drop (`http://romakase.local`) | on, needs the login code on the screen or the password |

#### Set the password

1. Press `START`, open `Connections` and select `Remote access`.
2. Select `Password` and type 8 characters or more.

One password opens SSH, `sudo` and Web Drop. It stays after a reboot and after
an OS update. To change it over SSH, run:

```sh
romakase-access set
```

`passwd` changes the password only until the next reboot.

If you forget the password, put an empty file with the name `reset-password` on
the `ROMAKASE` partition. Any computer can write to this partition. The next
start removes the password, the PIN of [kids mode](#kids-mode) and the file.

#### Log in to Web Drop

1. Press `START`, open `Games` and select `Upload games`.
2. Scan the QR code with a phone. The code logs you in.

On a computer, open `http://romakase.local` and type the login code from the
screen, or your password. The login code changes when Web Drop starts again.

Web Drop has no HTTPS. The browser sends a proof of the password, never the
password. Other people on the same network can still read the files that you
copy, so use Web Drop only on a network that you trust.

#### Use an SSH key

Set a password first, then copy your public key once:

```sh
ssh-copy-id romakase@romakase.local
```

RomakaseOS stores the SSH keys in `/userdata/system/ssh-user` and mounts that
folder at `/home/romakase/.ssh`. The keys stay after a reboot and an OS update.

To turn off SSH or Web Drop, open `Remote access` in the launcher. You can also
set `system.ssh.enabled=0` or `system.webdrop.enabled=0` in
[`romakase.conf`](#settings).

### Developer mode

Press `START`, open `System` and select `Developer mode`. When `No sleep` is on:

- Wi-Fi does not save power, so SSH answers faster.
- The picture does not become dark after 10 minutes.
- A closed lid does not stop a laptop.

The battery is empty sooner. The setting stays after a restart. Its name in
[`romakase.conf`](#settings) is `system.nosleep`.

## Supported systems

Each row is one folder under `/userdata/roms/`. The core is the libretro
core that runs the games inside the native player, `romakase-play`.
The shader is the built-in visual filter applied on top of the game.
All values come from [`config/defaults.yml`](config/defaults.yml).

| Folder | Group | Core | Shader | Other defaults |
|---|---|---|---|---|
| `romakase` | Romakase | `love` | native | [built-in original games](docs/game-spec.md) |
| `nes` | Nintendo | `nestopia` | `crt` | |
| `famicom` | Nintendo | `nestopia` | `crt` | |
| `fds` | Nintendo | `nestopia` | `crt` | |
| `snes` | Nintendo | `snes9x` | `crt` | |
| `sfc` | Nintendo | `snes9x` | `crt` | |
| `n64` | Nintendo | `mupen64plus_next` | `sharp` | `scaling: fit`, `aspect: 4:3` |
| `gb` | Nintendo | `mgba` | `lcd` | |
| `gbc` | Nintendo | `mgba` | `lcd` | |
| `gba` | Nintendo | `mgba` | `lcd` | |
| `sg-1000` | Sega | `genesis_plus_gx` | `crt` | |
| `mastersystem` | Sega | `genesis_plus_gx` | `crt` | |
| `gamegear` | Sega | `genesis_plus_gx` | `lcd` | |
| `megadrive` | Sega | `genesis_plus_gx` | `crt` | |
| `genesis` | Sega | `genesis_plus_gx` | `crt` | |
| `segacd` | Sega | `genesis_plus_gx` | `crt` | |
| `megacd` | Sega | `genesis_plus_gx` | `crt` | |
| `dreamcast` | Sega | `flycast` | `sharp` | `scaling: fit`, `aspect: 4:3`, [folders for `.gdi`](#dreamcast) |
| `pcengine` | NEC | `mednafen_pce_fast` | `crt` | |
| `pcenginecd` | NEC | `mednafen_pce_fast` | `crt` | |
| `tg16` | NEC | `mednafen_pce_fast` | `crt` | |
| `tg-cd` | NEC | `mednafen_pce_fast` | `crt` | |
| `psx` | Sony | `mednafen_psx_hw` | `sharp` | `scaling: fit`, `aspect: 4:3` |
| `dos` | Computer | `dosbox_pure` | `sharp` | `scaling: fit`, `aspect: 4:3` |
| `c64` | Computer | `vice_x64` | `crt` | `scaling: fit`, fast disk loads |
| `amiga` | Computer | `puae2021` | `crt` | `scaling: fit`, [Kickstart ROM](#amiga) |

The three built-in shader names map to these native GLSL shaders:

| Shader | Look |
|---|---|
| `crt` | CRT TV scanlines and phosphor grille |
| `lcd` | handheld LCD RGB subpixel grid |
| `sharp` | razor-sharp pixels (anti-shimmer in `fit` mode) |

Every system also uses the global defaults unless the table says otherwise:
integer scaling, the core's own aspect ratio, no smoothing, no run-ahead, no
rewind, and auto-save on exit with auto-load on start. Cartridge systems load
`.zip` and `.7z` archives transparently via `libarchive`, and multi-disc CD
games (`.m3u`) support in-game disc swapping from the Game Menu.

Only the cores above ship in the image.

## Dreamcast

Put `.chd` and `.cdi` games in `roms/dreamcast/`. A `.gdi` game has many files, so give it a folder of its own, such as
`roms/dreamcast/My Game/`. A BIOS is optional.

## DOS, Commodore 64 and Amiga

In these systems, the keyboard and the mouse belong to the computer. `F12`
opens the Game Menu, and all other keys go to the game. The gamepad keeps its
[hotkeys](#in-game-hotkeys). To type without a keyboard, open the Game Menu and
select `On-screen keyboard`.

### DOS

Put each game in one `.zip` file in `roms/dos/`. You do not need to extract it.
The core writes changed files, such as saved games, to `saves/dos/`. The `.zip`
file stays the same.

A game with more than one program shows a start menu. To skip the menu the next
time, select the program, press right to set `Auto Start`, and start it.

The gamepad presses keys of the keyboard. The usual layout is:

| Gamepad | Key |
|---|---|
| D-pad and left stick | Arrow keys |
| START, SELECT | Enter, Esc |
| South, east, west, north | Ctrl, Alt, Shift, Space |
| L1, R1, L2, R2 | 1, 2, 3, 4 |

The core has its own layout for many known games. Doom, Duke Nukem 3D and
Wolfenstein 3D use two sticks:

| Gamepad | Doom, Duke Nukem 3D, Wolfenstein 3D |
|---|---|
| Left stick | Walk |
| Right stick | Turn |
| R1 | Fire |
| L2 | Run |
| West | Open doors |
| START, SELECT | Enter, Esc |

On a handheld without sticks, use the usual layout for these games too. To do
this, add this line to [`romakase.conf`](#settings):

```ini
dos.core_opt.dosbox_pure_auto_mapping=false
```

### Commodore 64

Disk, tape, program and cartridge files work, for example `.d64`, `.t64`,
`.prg` and `.crt`. For a game with more than one disk, add an `.m3u` file with
one disk name on each line.

The gamepad is the joystick. On a keyboard, the arrow keys move the joystick
and the right `Alt` key is the fire button. If the joystick does not move, press
the right `Ctrl` key, which changes the joystick port.

### Amiga

Floppy, hard drive and CD games work, for example `.adf`, `.hdf`, `.lha` and
`.cue`. The Amiga needs a Kickstart ROM, which is under copyright, so the image
does not contain it. Copy the ROM from your own Amiga to `/userdata/bios/`:

| Games | File name |
|---|---|
| Floppy games (Amiga 500) | `kick34005.A500` |
| Hard drive and `.lha` games (Amiga 1200) | `kick40068.A1200` |
| CD games (Amiga CD32) | `kick40060.CD32` and `kick40060.CD32.ext` |

Without the file, the core uses the free AROS ROM, which runs only a part of the
floppy games. CD32 games need both CD32 files.

## Controls

`romakase-ui` handles menu navigation and `romakase-play` handles gameplay and
the Omarchy-styled in-game Game Menu. RomakaseOS sets up gamepads with the SDL
GameController layout, so button positions are the same on every pad that SDL
knows. "South, east, west, north" mean the four face buttons by position. On an
Xbox pad they are A, B, X and Y.

### Launcher

| Action | Pad | Keyboard |
|---|---|---|
| Change system | D-pad left / right | Left / Right |
| Previous / next game | D-pad up / down | Up / Down |
| Move 6 games at a time | L1 / R1 | Q / W |
| Play the highlighted game | A (south) | Z or Enter |
| Show the system again | B (east) | X or Backspace |
| Mark a favorite | Y (north) | S |
| Show only favorites | SELECT while a game is selected | Right Shift |
| Open the [profiles](#profiles) | SELECT while the system shows, or in Continue Playing | Right Shift |
| Search | X (west) | A |
| Menu | START | Tab or Esc |

The menu has its groups on the left and the rows of the selected group on the
right. Press up or down to select a group, and press A or right to go to its
rows. B goes back to the groups and then to the games. In `Colours`, left and
right change the colour scheme.

In the search and in the password fields, the keyboard types text. `Enter`
confirms the text, and `Esc` closes the field.

### Power button

A press of the power button asks before the device turns off. A game stands
still while you answer.

- To continue, select **Keep playing** or press B.
- To turn the device off, select **Turn off**. The game first gets 10 seconds
  to save.
- To turn the device off without the question, hold the button for 3 seconds.
  The button of most PCs reports only a short press. There, the firmware turns
  the PC off at once after about 4 seconds.

### In-game hotkeys

Hold **SELECT** and press a second button. On a keyboard, hold **Right
Shift** instead. On Anbernic H700 handhelds, the dedicated **M** button also
opens the Game Menu directly.

| Action | Gamepad (hold SELECT) | Keyboard (hold Right Shift) |
|---|---|---|
| Quit to `romakase-ui` | START | Enter |
| Game Menu | A (south) / M | Z (or F1 / Esc) |
| Save state | R1 | W (or F2) |
| Load state | L1 | Q (or F4) |
| Next / previous state slot | D-pad up / down | Up / Down |
| Fast-forward | D-pad right | Right (or Space) |
| Rewind (only if `rewind=true`) | D-pad left | Left |
| Screenshot | Y (north) | S (or F8) |
| Pause | X (west) | A |

### Keyboard mirror

The keyboard works as player 1's pad, except in
[DOS, Commodore 64 and Amiga](#dos-commodore-64-and-amiga):

| Keyboard | Pad button |
|---|---|
| Right Shift | SELECT |
| Enter | START |
| Z, X, A, S | south, east, west, north |
| Q, W | L1, R1 |
| Arrow keys | D-pad |

So Right Shift + Enter quits a game, and Right Shift + Z (or F1) opens the
Game Menu.

To change a hotkey, set `hotkeys.<action>=<button>` in
[`romakase.conf`](#settings). Button names are `south`, `east`, `west`,
`north` (or `a`, `b`, `x`, `y`), `select`, `start`, `guide`, `l1`, `r1`,
`l3`, `r3`, `dpad_up`, `dpad_down`, `dpad_left` and `dpad_right`. Use `none`
to turn a hotkey off.

## Phone gamepad

A phone can be a gamepad. It needs a browser and the same network, and no app.

1. Press `START`, open `Connections` and select `Phone gamepad`.
2. Scan the QR code with the phone.

Up to 4 phones can play at the same time, and each phone is one player. A phone
can also join while a game runs. Select `Use stick` to change the D-pad to an
analog stick. In an emulator, `MENU` opens the Game Menu.

To connect without the QR code, open `http://romakase.local/pad` and type the
login code from the screen. This code opens only the gamepad. It does not open
the files and settings of Web Drop.

- The phone has no right stick.
- When a phone leaves the page, its player stays for 20 seconds. The phone then
  comes back as the same player.
- The gamepad is a part of Web Drop, so it does not work when Web Drop is off.

## Community

Players share LÖVE games, colour schemes and shaders for RomakaseOS. Browse
them [on the website](https://bjarneo.github.io/romakase/games/) or in the
launcher. Press `START`, open `Games`, select `Community`, and press left or
right to change between the three lists.

### Games

1. Press `START`, open `Games` and select `Community`.
2. Select a game and press A.
3. Read the question, then press A to install the game.

The game goes to the `Romakase` section. A check mark shows an installed game,
and an arrow shows a game with a new version. Press A to play or to update it,
or X to remove it. The saves of a removed game stay.

> **Install these games at your own risk.** RomakaseOS does not check them. A
> game is a program, so it can read, change and delete your games, saves and
> settings. The question before the installation has a QR code for the
> repository of the game.

The launcher compares the size and the SHA-256 of each download with the list
of the website. It never replaces a file that you copied to the `Romakase`
folder. Kids mode hides `Community`.

### Colour schemes and shaders

- **Colour schemes:** The launcher shows itself in the colours of the selected
  scheme. Press A to install it and to use it. Each profile can have another one.
- **Shaders:** Press A to install the selected shader. Then select it under
  `Shader` in the group `Picture` of the menu, or in the Game Menu while a game runs.

An arrow marks a new version. Press X to remove a colour scheme or a shader. A
game whose shader is gone starts with `sharp`.

The files are text files, so you can also write your own:

```text
/userdata/system/schemes/my-colours.conf    label=My Colours, bg=#1a1b26 and 6 more colours
/userdata/system/shaders/my-shader.glsl     a fragment shader
```

The launcher never replaces or deletes a file that you wrote.

### Share your own

A game is a link to a GitHub repository with tagged releases. A colour scheme
or a shader is a folder in this repository.
[`community/README.md`](community/README.md) has the steps and the rules.

## Profiles

Each person can have a profile with own saves, save states, play history,
favorites and colours. [Kids mode](#kids-mode) is also different for each profile.
All profiles share the games and the other settings.

The launcher asks `Who plays?` at each start. Press left or right to select a
profile, then press A. To choose one of the 50 avatars, press Y. `New` adds a
profile.

1. Press `START`, open `Players` and select `Profile`. In Continue Playing, `SELECT`
   opens the same page.
2. Select `Add a profile` and type a name.
3. Choose an avatar and press A.

The new profile is active at once. The launcher shows its name next to the clock. The
question at the next start has the profile of the last time selected.

- To change to another profile, press A on its name.
- To give a profile a new name, press Y.
- To change its avatar, press `SELECT`.
- To delete a profile, press X and read the question. This also deletes its saves.
  The first profile and the active profile cannot go away.

To start without the question, set `Ask at each start` to `Off` on the same page.
The launcher then opens the profile of the last start.

The first profile has the saves from before, in `/userdata/saves` and
`/userdata/states`. The other profiles have a folder in `/userdata/profiles`.
The limit is 8 profiles. A profile has no password of its own.

## Kids mode

In kids mode, the launcher shows and starts only the games that you pick. A PIN
of 4 digits protects the choice.

1. Press `START`, open `Players` and select `Kids mode`.
2. Select `Kids mode` again to turn it on.
3. Pick the games with A. A press on the name of a system picks all its games.
4. Press `START` and choose a PIN.

Continue Playing and the search hide all other games too. The menu keeps only
the colour scheme, the music, the volume, `Phone gamepad`, `Profile`, `Kids mode`,
`Restart` and `Power off`.
Kids mode stays on after a restart.

To change the games or to turn kids mode off, open `Kids mode` and type the PIN.
After 5 wrong PINs, the launcher waits 30 seconds.

A child can have its own [profile](#profiles). Kids mode, the picked games and the
play time then apply only to that profile. The PIN is the same for all profiles, and
a child needs it to open a profile without kids mode, also at the start.

### Limit the play time

To set a limit, open `Kids mode` and change `Time each day` with left and right.
The choices are 15 minutes to 3 hours, or no limit.

- The main screen shows the minutes that are left next to the clock.
- The game shows a countdown for 8 seconds when 5 minutes are left, and again in
  the last minute.
- When the time is over, the game saves and closes. This is the auto-save of an
  emulator or the save of a LÖVE game. When `autosave` is off, an emulator keeps
  only the battery save.
- No game starts after that. Press A on a game and type the PIN to add 30 minutes.

Only the time in a game counts. The time in the launcher and the time asleep do
not count. The next day starts at midnight and has the full time again.
A device without a network and without a clock battery can keep an old date.
The full time then comes back when the clock is right again.

### Pick games and reset the PIN

Maki Stack, Neon Drift and Omarchy Dash are picked from the start. For your own
games, the launcher also reads `<kidgame>true</kidgame>` from
`roms/<system>/gamelist.xml`. Your choice in the launcher replaces that value.

If you forget the PIN, put an empty file with the name `reset-password` on the
`ROMAKASE` partition and restart. This also removes the
[password](#login-and-security).

SSH, Web Drop and the files on the drive do not use the PIN. A person with the
password, or with the drive in another computer, can change all settings.

## Look and feel

RomakaseOS ships its own native frontend and player inside a single C++20 binary
(`romakase-ui` / `romakase-play`), built on SDL2 and OpenGL (OpenGL ES 3.0 for
the launcher, software cores, H700 handhelds, and browser demo; OpenGL 3.3+
Core for hardware-accelerated N64 and PSX on PC).

- **Game browser (`romakase-ui`):** One screen, made for a TV. The art of the
  selected system or the capture of the selected game fills the left side. The
  games of the system stand on the right of a slanted line, and slices of the
  next systems stand at the edges. The menu and the Game Menu use the same
  slanted line. The screens use Jersey 15, a pixel font that snaps to whole
  display pixels. Notes and the search use JetBrains Mono.
- **Game details:** The launcher reads `<name>`, `<desc>`, `<genre>` and
  `<players>` from `roms/<system>/gamelist.xml`. It looks for captures in
  `media/<system>/screenshots` first and for box art in
  `media/<system>/covers` last. Games without a capture show the console.
- **Loading screen:** While a game loads, the launcher shows its capture, its
  title and the buttons for the Game Menu and the exit. The loading screen
  stays until the first picture of the game. When a game cannot start, the
  launcher returns to the list and shows `<title> did not start`.
- **Native player & Game Menu (`romakase-play`):** Zero-copy texture streaming,
  built-in single-pass `sharp`, `crt`, and `lcd` shaders, lock-free Dynamic
  Rate Control (DRC) audio resampling, XOR-delta rewind, single-instance
  run-ahead, periodic atomic battery saves, and a matching Omarchy in-game
  **Game Menu** (`SELECT + A`, `M` on H700, or `F1`/`Esc`) with save-state
  thumbnail previews, live video toggles, an on-screen keyboard for computers,
  controller switching (e.g. PSX
  DualShock), multi-disc control, core options, and one-click persistence back
  to `romakase.conf`.

The UI and Game Menu share 12 colour schemes from Omarchy's themes:

| | | |
|---|---|---|
| Tokyo Night (default) | Catppuccin | Gruvbox |
| Nord | Everforest | Kanagawa |
| Matte Black | Ristretto | Retro 82 |
| Hackerman | Lumon | Ethereal |

To switch colour schemes, toggle background music, or adjust game defaults,
press **START** to open the menu. Changes save straight to
`/userdata/system/romakase.conf`.

Players share more of them, see
[Colour schemes and shaders](#colour-schemes-and-shaders).

The UI scales its virtual 1920x1080 layout cleanly to 16:9, 16:10, and 4K
displays.

## Settings

All your settings live in one file: `/userdata/system/romakase.conf`.
RomakaseOS creates it on first boot from a template that lists every key. The
format is one `key=value` per line. If a key appears twice, the last line
wins.

### How a setting is resolved

`romakase-configgen` is the program that starts every game. Before each
launch it reads three layers. A later layer overrides an earlier one:

1. `global:` in `/usr/share/romakase/defaults.yml` (from
   [`config/defaults.yml`](config/defaults.yml)): defaults for every system.
2. `systems.<system>:` in the same file: defaults for one system.
3. `/userdata/system/romakase.conf`: your settings. Inside this file,
   `global.<key>` applies first, then `<system>.<key>`, then
   `<system>["<rom file>"].<key>` for one game.

Then it launches `romakase-play` (or `love` for `.love` originals) directly with
the resolved core, shader, hotkeys, and core options.

### Example

```ini
# Every system: CRT shader
global.shader=crt
# Game Boy Advance: raw pixels instead
gba.shader=sharp
# One game: one frame of run-ahead
snes["Chrono Trigger.sfc"].runahead=1
# Any libretro core option
psx.core_opt.beetle_psx_hw_internal_resolution=2x

# Wi-Fi (applied at boot)
wifi.enabled=1
wifi.ssid=MyNetwork
wifi.key=secret
```

### Keys

| Key | Values | Meaning |
|---|---|---|
| `shader` | `crt`, `lcd`, `sharp`, the name of a file in `system/shaders`, or an absolute `.glsl` path | visual filter |
| `scaling` | `integer`, `fit`, `stretch` | how the picture fills the screen |
| `aspect` | `core`, `4:3`, `16:9`, `8:7`, `square`, `full` | aspect ratio |
| `smooth` | `true`, `false` | bilinear filtering |
| `vsync` | `true`, `false` | sync swap to display refresh |
| `runahead` | `0` to `4` | frames of run-ahead (lower input lag) |
| `rewind` | `true`, `false` | allow rewind |
| `autosave` | `true`, `false` | save on exit, load on start |
| `show_fps` | `true`, `false` | show frame rate |
| `audio_latency` | `16` to `200` | target audio buffer in ms |
| `core` | libretro core name | override the core |
| `hotkeys.<action>` | button name | see [Controls](#controls) |
| `core_opt.<option>` | any value | libretro core option |

Game settings apply the next time a game starts. A `.love` game draws its own
picture and saves its own progress, so only `show_fps` applies to it. The
menu hides the other keys for the Romakase system.

**Save settings** in the Game Menu saves only the settings that you changed.

These system keys apply at the next boot:

| Key | Default | Meaning |
|---|---|---|
| `ui.scheme` | `tokyo-night` | active colour scheme |
| `ui.music` | `on` | menu background music |
| `ui.welcome` | not set | `done` after the introduction |
| `profile.active`, `profile.list` | the first profile | the [profiles](#profiles), set them in the launcher |
| `profile.<id>.name` | `Player <number>` | name of a profile, the first one has the id `main` |
| `profile.<id>.avatar` | a different one for each profile | avatar of a profile, the names are in `packages/romakase-ui/app/avatars.hpp` |
| `ui.pick_profile` | `1` | ask at each start which person plays |
| `profile.<id>.ui.scheme` | `ui.scheme` | colour scheme of a profile |
| `profile.<id>.kids.enabled`, `profile.<id>.kids.minutes` | `0` | kids mode of a profile |
| `kids.enabled` | `0` | [kids mode](#kids-mode), set it in the launcher |
| `kids.minutes` | `0` | play time for each day in kids mode, `0` is no limit |
| `system.hostname` | `romakase` | network name |
| `system.timezone` | `UTC` | time zone, for example `Europe/Oslo` |
| `system.gamescope` | `auto` | `auto` tries gamescope first; `0` (or `false`, `no`, `off`) always uses cage |
| `system.ssh.enabled` | `1` | SSH server, starts only with a password or an SSH key |
| `system.nosleep` | `0` | [no sleep](#developer-mode), for work over SSH |
| `system.webdrop.enabled` | `1` | browser upload portal at `http://romakase.local` |
| `wifi.enabled`, `wifi.ssid`, `wifi.key` | `0`, empty, empty | Wi-Fi network (or open **START > Connections > Wi-Fi** in the launcher) |

You can configure Wi-Fi and Bluetooth controllers directly from the **START**
menu in `romakase-ui`, or over SSH with `nmtui` and `bluetoothctl`.

To check what a game will get without starting it, run:

```sh
romakase-configgen --system snes --rom /userdata/roms/snes/game.sfc --dry-run
```

It prints the resolved player config and the command it would run.

## How it works

### Disk layout

| Partition | Label | Size | Format | Contents |
|---|---|---|---|---|
| 1 | `ROMAKASE` | 1536 MiB | FAT32, EFI system partition | boot loader, kernel, initramfs, `romakase.sfs`, their `.prev` copies, optional `overlay.tar.zst` |
| 2 | `SHARE` | 256 MiB, grows on first boot | ext4 | your data, mounted at `/userdata` |

The EFI system partition (ESP) is the partition that UEFI firmware reads to
find a boot loader. RomakaseOS mounts it read-only at `/run/romakase/boot`.

The root filesystem `/` is not a partition. It is built in memory on every
boot:

- **Lower layer:** `romakase.sfs`, a SquashFS image. SquashFS is a compressed,
  read-only filesystem. RomakaseOS compresses it with zstd.
- **Upper layer:** a tmpfs, a filesystem that lives in RAM.
- **OverlayFS** joins the two. Reads come from the SquashFS image. Writes go
  to RAM and are lost at power-off, unless you save them with
  `romakase-save-overlay`.

`/userdata` holds everything that persists:

```
roms/<system>/        games, one folder per system
bios/                 BIOS and firmware files
saves/<system>/       in-game battery saves
states/<system>/      save states
profiles/<id>/        saves, states and state.json of each profile after the first
screenshots/          screenshots
media/                optional scraped artwork (<system>/covers, screenshots, ...)
system/romakase.conf  your settings
system/state.json     play history, favorites, the games and the time for kids
system/community/     the covers and the installed games of the community
system/schemes/       more colour schemes, <name>.conf
system/shaders/       more shaders, <name>.glsl
system/core-options/  per-core libretro options saved from the Game Menu
system/shader-cache/  compiled shaders of Mesa, safe to delete
system/nm-connections Wi-Fi profiles      (bind-mounted to /etc/NetworkManager/system-connections)
system/bluetooth      Bluetooth pairings  (bind-mounted to /var/lib/bluetooth)
system/access         password hashes     (only root can change them)
system/ssh            SSH host keys       (bind-mounted to /etc/ssh/host_keys)
system/ssh-user       SSH user keys       (bind-mounted to /home/romakase/.ssh)
readme.txt            a short guide for users
```

### Boot flow

```
UEFI firmware
  └─ systemd-boot (ROMAKASE/EFI/BOOT/BOOTX64.EFI, instant boot; Space for menu)
       └─ vmlinuz-linux + initramfs-romakase.img
            └─ romakase initramfs hook
                 ├─ draw the boot picture (romakase-splash)
                 ├─ find the ROMAKASE partition, mount it read-only
                 ├─ loop-mount romakase.sfs           → lower layer
                 ├─ mount a tmpfs                     → upper layer
                 ├─ unpack overlay.tar.zst, if saved  → upper layer
                 └─ mount OverlayFS(lower, upper) as /
  └─ systemd
       ├─ mount SHARE at /userdata, bind-mount Wi-Fi, Bluetooth, SSH state
       ├─ romakase-firstboot-grow   (first boot only)
       ├─ romakase-userdata-init    (create folders, seed config)
       ├─ romakase-system-setup     (apply system.* and wifi.* settings)
       └─ getty on tty1, autologin as romakase
            └─ romakase-session
                 └─ gamescope -f -- romakase-ui (or cage -d -s -- romakase-ui)
                      └─ romakase-configgen → romakase-play (or love)
```

- **systemd-boot** is the boot loader. It has two entries: **Romakase** and
  **Romakase (Recovery)**.
- The **initramfs** is the small early-boot filesystem that the kernel runs
  first. RomakaseOS adds its own hook, `romakase`, which builds the overlay
  root.
- **romakase-splash** draws the logo on the framebuffer until the launcher
  starts. An error message on the console stays visible.
- **gamescope** is Valve's compositor for games. It needs a Vulkan GPU that
  can drive the display directly.
- **cage** is a minimal kiosk compositor that works on almost any display.
  `romakase-session` uses it when gamescope exits within 20 seconds of start,
  as it does in most VMs and on GPUs that gamescope cannot drive. The
  fallback stays on until the next boot.
- When you quit `romakase-ui`, the login ends and autologin starts it again.
- On the Anbernic handhelds the menu starts first and without a login. See
  [Fast start](docs/anbernic-h700.md#fast-start).

`romakase-ui` launches every game through `romakase-configgen` /
`romakase-play`, releasing controllers and audio while the game runs and
resuming cleanly on exit.

### Saving system changes: `romakase-save-overlay`

Changes outside `/userdata` live in RAM. An example is a package that you
installed with pacman. To keep these changes, run:

```sh
romakase-save-overlay             # save the RAM layer to ROMAKASE/overlay.tar.zst
romakase-save-overlay --discard   # delete the saved layer; next boot is clean
```

The command skips logs, caches, `/tmp` and `/run`. A normal boot restores the
saved layer. The Recovery entry ignores it.

### Updates: `romakase-update`

To update from the launcher:

1. Press **START**, open **System** and select **System update**. The page looks for a newer release.
2. Select **Install**. You can play while the update installs.
3. Select **Restart now**.

To return to the old version, select **Go back to** on the same page, then
restart. Your games, saves and settings stay.

The page uses `romakase-update`, which you can also run over SSH:

```sh
romakase-update --check       # look for a newer release
romakase-update --install     # install the newest release
romakase-update --status      # list installed files
romakase-update --rollback    # swap the current and .prev sets
```

The kernel, the initramfs and `romakase.sfs` always move together as one set.
`romakase-update` installs a new set and keeps the old one as `.prev`.

Each release has a signed manifest. It contains the device type, the version,
the build date, and the size and SHA-256 hash of every file. The public key is
in `/usr/share/romakase/update-signers` on the device. `romakase-update`
refuses an update in these cases:

- The signature is missing or not valid.
- A file does not match its hash in the manifest.
- The update is for another device type.
- The update is older than the installed system.

To install a signed update from another place, give a folder or a web address:

```sh
romakase-update /path/to/update
romakase-update https://host/update/
```

The update runs in this order:

1. Download the manifest and check its signature.
2. Check the battery and the free space.
3. Download the files to `/userdata/system/.update`. If the connection stops,
   the next run continues the download.
4. Copy the new files to ROMAKASE as `*.new`, then read them back and check
   them against the manifest.
5. Rename the current set to `*.prev`, then `*.new` to the current set. If the
   `*.prev` set runs, it stays, and the new system replaces the other set. This
   is the case in Recovery, after a rollback and after an update without a
   restart.
6. Move a saved overlay to `overlay.tar.zst.prev`, because it belongs to the
   old system.
7. Point the Recovery entry at the `.prev` set.

If a check fails, the current system stays untouched. Reboot to start the
new system.

Because of step 6, changes you saved with `romakase-save-overlay` do not carry
over to the new system. Make them again after an update. The password from
`romakase-access` stays, because it is on SHARE.

#### Update from version 0.5.2 or older

These versions have an updater without signature checks and without `--install`.
Give the address of the release once. A handheld needs
[other commands](docs/anbernic-h700.md#4-update-the-os-over-wi-fi).

```sh
romakase-update https://github.com/bjarneo/romakase/releases/latest/download/
```

#### Install your own build

A build has no signature. Use `--unsigned` to install it. This option needs the
account password.

```sh
# On your computer
python3 -m http.server 8000 --directory out/update

# From another terminal on your computer
ssh -t romakase@romakase.local 'romakase-update --unsigned http://<computer-ip>:8000/ && sudo systemctl reboot'
```

To install an older release, use `--allow-older`. This option also needs the
account password.

### Recovery boot entry

**Romakase (Recovery)** adds two kernel options:

| Option | Effect |
|---|---|
| `romakase.prev=1` | boot `romakase.sfs.prev`, or `romakase.sfs` if no `.prev` exists |
| `romakase.nooverlay=1` | ignore the saved `overlay.tar.zst` |

Before the first update there is no `.prev` set. Recovery then boots the
current system without the saved overlay. Use it when an update or a saved
change breaks the boot. Pick it in the boot menu, or set it for the next boot
only over SSH:

```sh
sudo bootctl set-oneshot romakase-recovery.conf && sudo systemctl reboot
```

### First-boot SHARE growth

The image is small, so SHARE starts at 256 MiB. On the first boot,
`romakase-firstboot-grow` runs once:

1. Move the backup GPT header to the real end of the disk.
2. Grow the SHARE partition to fill the disk (`growpart`).
3. Grow the ext4 filesystem (`resize2fs`).
4. Write the marker `/userdata/system/.grown`, so it never runs again.

## Build from source

The build produces a flashable disk image from this repository. Every Arch
package comes from one dated snapshot of the
[Arch Linux Archive](https://archive.archlinux.org/). The date is pinned in
[`config/pacman.conf`](config/pacman.conf) (currently `2026/12/15`). The same
commit therefore resolves the same package versions.

To move to a newer snapshot, change the date in both `Server =` lines in
`config/pacman.conf`. The container build and the image's own pacman
mirrorlist read the date from that file.

The build has three stages, and a fourth stage for the installer:

| Stage | Script | Runs as | Does |
|---|---|---|---|
| repo | `scripts/build-repo.sh` | normal user | builds `packages/*` with makepkg into the local repo `out/repo` |
| rootfs | `scripts/build-rootfs.sh` | root | pacstraps `config/packages.list`, copies `overlay-rootfs/`, creates the user, enables services, builds the initramfs |
| image | `scripts/build-image.sh` | root | builds `romakase.sfs`, the ROMAKASE and SHARE partitions, the GPT disk image and the update bundle |
| iso | `scripts/build-iso.sh` | root | builds the installer ISO from the update bundle |

### Option A: in a container (any Linux host)

You need Docker or Podman. You do not need sudo on the host.

```sh
./scripts/build-in-container.sh              # repo, rootfs and image
./scripts/build-in-container.sh image        # one stage: repo, rootfs, image or iso
```

The script runs the stages in a privileged `archlinux:base-devel` container.
It pins the container's pacman to the same snapshot. It keeps downloaded
packages in the volume `romakase-pacman-cache` and build files in the volume
`romakase-work`.

| Variable | Effect |
|---|---|
| `ENGINE` | `docker` or `podman` (default: `docker` if installed) |
| `FORCE=1` | rebuild every local package |
| `ROMAKASE_BUILDER_IMAGE` | use another builder image |
| `SFS_LEVEL`, `IMG_LEVEL`, `NO_ZST` | see [Option B](#option-b-natively-on-arch-linux); `SFS_LEVEL=3 NO_ZST=1` gives a fast test build |

### Option B: natively on Arch Linux

Install the build tools:

```sh
sudo pacman -S --needed base-devel arch-install-scripts squashfs-tools \
  dosfstools e2fsprogs util-linux mtools zstd git
```

Then run the three stages. `build-repo.sh` must run as a normal user, because
makepkg refuses to run as root. It uses `sudo` to install build dependencies.

```sh
./scripts/build-repo.sh            # normal user
sudo ./scripts/build-rootfs.sh     # root
sudo ./scripts/build-image.sh      # root
```

`build-image.sh` needs no loop devices or mounts. It fills the FAT32
partition with mtools and the ext4 partition with `mkfs.ext4 -d`, so it also
works inside containers.

| Variable | Effect |
|---|---|
| `FORCE=1` | rebuild packages that are already in `out/repo` |
| `ROMAKASE_WORK` | scratch folder (default: `work/`) |
| `ROMAKASE_VERSION` | version string (default: snapshot date + git revision) |
| `SFS_LEVEL` | zstd level for `romakase.sfs` (default: 19) |
| `IMG_LEVEL` | zstd level for the `.img.zst` (default: 19) |
| `NO_ZST=1` | skip compressing the disk image |

To rebuild only some packages, pass their names:
`./scripts/build-repo.sh romakase-theme`.

### Build the installer ISO

The iso stage needs `out/update` from the image stage:

```sh
./scripts/build-in-container.sh iso
```

The stage compiles `installer/` and packs it with the kernel into one EFI file.
The installer runs from the initramfs and draws on the framebuffer of the
firmware, so it needs no GPU driver. The drivers come from `romakase.sfs`.

The workflow `.github/workflows/iso.yml` builds the ISO on GitHub. It takes the
system from a release, so it does not need the other stages. It also installs
from the ISO in QEMU, and stops if the installation fails.

```sh
gh workflow run iso.yml                              # the latest release
gh workflow run iso.yml -f tag=v0.6.0 -f attach=true # also add the ISO to the release
```

The ISO is in the artifact `installer-iso` of the run. The release workflow runs
the same job and adds the ISO to each new release.

For a build without a container, also install `mkinitcpio`, `libisoburn`,
`efibootmgr`, `libwebp` and `xxhash`. Then run `sudo ./scripts/build-iso.sh`.

### Output

| Path | Contents |
|---|---|
| `out/repo/` | the local pacman repo with the packages from `packages/` |
| `out/romakase.sfs` | the root filesystem |
| `out/romakase-x86_64.img` | raw GPT disk image, for QEMU or `dd` |
| `out/romakase-x86_64.img.zst` | the same image, compressed, for flashing |
| `out/update/` | update bundle for `romakase-update` |
| `out/romakase-installer-x86_64.iso` | installer for the internal drive, from the iso stage |

`romakase.sfs` must stay below 4 GiB, the FAT32 file size limit. The build
also warns when ROMAKASE cannot hold two boot sets, which updates need.

### Sign an update

`scripts/sign-update.sh` writes the manifest of an update bundle and signs it
with `ssh-keygen`:

```sh
./scripts/sign-update.sh out/update
```

The private key is not in this repository. The public key is in
`overlay-rootfs/usr/share/romakase/update-signers`, and the build puts it in the
image. A fork needs its own key pair:

1. Create the key pair.

   ```sh
   install -d -m 0700 ~/.local/share/romakase
   ssh-keygen -t ed25519 -N '' -C romakase-update -f ~/.local/share/romakase/update-signing-key
   ```

2. Replace the public key in `update-signers`.
3. Save the private key as the repository secret `UPDATE_SIGNING_KEY`. The
   release workflow reads it, and stops when it is missing.

   ```sh
   gh secret set UPDATE_SIGNING_KEY < ~/.local/share/romakase/update-signing-key
   ```

`scripts/test-update.sh` tests the updater in a container.
`scripts/test-kids.sh` tests kids mode and the introduction without a screen.
`scripts/test-community.sh` tests the installation of community games, colour
schemes and shaders against a local web server.
`scripts/test-shaders.sh` compiles the community shaders for a PC and for a
handheld.

## Test in QEMU

`scripts/run-qemu.sh` boots `out/romakase-x86_64.img` in QEMU with UEFI
firmware (OVMF). It gives the VM 4 GB of RAM and 4 CPUs, and uses KVM when
`/dev/kvm` exists.

```sh
./scripts/run-qemu.sh                      # window with GL graphics and audio
./scripts/run-qemu.sh --headless           # no window: VNC on 127.0.0.1:5900, serial console in the terminal
./scripts/run-qemu.sh --snapshot           # throw away all disk writes on exit
./scripts/run-qemu.sh --grow 16G           # enlarge the image first, to test SHARE growth
./scripts/run-qemu.sh path/to/other.img    # boot another image
```

`--grow` resizes the image file in place.

For the window mode the host needs QEMU with GTK display and OVMF (on Arch:
`qemu-desktop` and `edk2-ovmf`). If the host has no `qemu-system-x86_64`,
the script runs QEMU headless in an Arch container with Docker or Podman.
In the serial console, press `Ctrl-a x` to quit.

To use SSH in the VM, [set a password](#login-and-security) in the launcher
first. The SSH server has port 2222 on the host.

```sh
ssh -p 2222 romakase@127.0.0.1
```

QEMU cannot give gamescope a Vulkan GPU that drives the display, so in a VM
`romakase-ui` runs under the cage fallback. On real Intel and AMD hardware
gamescope runs as normal.

### Test the installer

`scripts/test-iso.py` installs from the ISO to a virtual drive, restarts, and
waits until the new system answers. It needs QEMU, OVMF and `/dev/kvm`, on Arch
Linux, Debian or Ubuntu.

```sh
./scripts/test-iso.py                      # USB stick to NVMe drive
./scripts/test-iso.py --drive sata         # other drives: sata, virtio, emmc
./scripts/test-iso.py --twice              # install over RomakaseOS
./scripts/test-iso.py --fault iso          # damaged ISO: the drive must not change
./scripts/test-iso.py --fault drive        # drive with write errors
./scripts/test-iso.py --shots /tmp/shots   # save a picture of each screen
```

## Repository layout

```
config/
  defaults.yml        omakase defaults: global and per-system settings
  packages.list       packages installed into the image
  pacman.conf         pinned Arch Linux Archive snapshot
  h700/               boards, packages and package lock of the handheld image
kernel/h700/          patches, configuration and device trees of the handheld kernel
packages/             PKGBUILDs built into out/repo
  romakase-configgen/   defaults, romakase.conf template, user readme
  romakase-games/       built-in RomakaseOS original games
  romakase-theme/       logo, icons, scenes, launcher font, system logos, and menu music
  romakase-ui/          native SDL2/OpenGL launcher, libretro runner (romakase-play), configgen, Web Drop, phone gamepad, and boot picture
games/                source files for built-in RomakaseOS LÖVE games
community/            links to the LÖVE games, and the colour schemes and shaders that players share
installer/            installer of the ISO: screens, drive setup and initramfs hook
overlay-rootfs/       files copied as-is into the root filesystem
  etc/                  initramfs hook, fstab, systemd units, SSH, sudo
  usr/local/bin/        romakase-* tools
scripts/
  build-in-container.sh build-repo.sh build-rootfs.sh build-image.sh build-iso.sh
  image-parts.sh        partitions and boot files that the image and the ISO share
  run-qemu.sh           boot the image in QEMU
  build-h700.sh         build the handheld image
  build-h700-kernel.sh  build the handheld kernel and U-Boot from source
  build-h700-mesa.sh    build the handheld graphics driver without LLVM
  h700-packages.sh      download or update the locked Arch Linux ARM packages
  h700-boot-files.sh    list the files that the handheld reads first at a start
  sign-update.sh        sign a release for romakase-update
  test-*.sh             checks for updates, passwords, Web Drop, the phone gamepad, kids mode, profiles, community games and shaders
  preview-shader.sh     draw a picture with a shader
  test-iso.py           install from the ISO in QEMU
  make-installer-font.py  regenerate the font of the installer
  make-avatars.py       regenerate the avatars of the profiles
  make-branding.py      regenerate the branding PNGs
docs/screenshots/     README screenshots
```

The tools in `overlay-rootfs/usr/local/bin/`:

| Tool | Job |
|---|---|
| `romakase-session` | start `romakase-ui` under gamescope, or cage as a fallback |
| `romakase-userdata-init` | create the `/userdata` folders and seed config files |
| `romakase-system-setup` | apply `system.*` and `wifi.*` settings at boot |
| `romakase-firstboot-grow` | grow SHARE on first boot using `sfdisk` and `resize2fs` |
| `romakase-save-overlay` | save or discard the RAM layer |
| `romakase-update` | install, inspect or roll back system updates |
| `romakase-access` | set the password for SSH, sudo and Web Drop |

`romakase-play`, `romakase-configgen`, and `romakase-webdrop` are symlinks to `/usr/bin/romakase-ui`.

## Credits and licences

RomakaseOS builds on the work of these projects:

- **[libretro](https://www.libretro.com/) cores**: the emulator cores listed in
  [Supported systems](#supported-systems), hosted natively by `romakase-play`.
  Each core keeps its own licence.
- **[LÖVE](https://love2d.org/)**: the Lua game engine
  that runs the built-in RomakaseOS original games.
- **[SDL2](https://www.libsdl.org/)** (zlib), **FreeType**, **libarchive**,
  **libwebp**, **libpng**, **libjpeg-turbo**, and **libsndfile**: libraries
  powering `romakase-ui` and `romakase-play`.
- **Linear system logos** (CC BY-NC-SA): monochrome white console logos
  rasterized into `packages/romakase-theme/logos/`.
- **[Jersey 15](https://github.com/scfried/soft-type-jersey)**: the pixel font
  of the launcher screens. SIL Open Font License (OFL).
- **[JetBrains Mono](https://www.jetbrains.com/lp/mono/)**: the font of the
  search and of the notes in the menu. SIL Open Font License (OFL).
- **[Omarchy](https://omarchy.org)**: the design language, the theme picker
  layout and the 12 colour palettes, and the omakase idea of opinionated
  defaults.
- **[gamescope](https://github.com/ValveSoftware/gamescope)** and
  **[cage](https://github.com/cage-kiosk/cage)**: the compositors.
- **[Arch Linux](https://archlinux.org)** and
  **[Arch Linux ARM](https://archlinuxarm.org)**: the packages of the PC image
  and the handheld image. Each package keeps its own licence.
- **[ROCKNIX](https://rocknix.org)** (GPL-2.0): the H700 kernel patches, the
  kernel configuration, the device trees, the panel files, the U-Boot patches
  and the joypad driver.
- **[h700-suspend-stub](https://github.com/MagnominusGit/h700-suspend-stub)**
  (GPL-2.0-or-later): the program by kailashrs that lets a handheld sleep.
- **[U-Boot](https://u-boot.org)** (GPL-2.0-or-later) and
  **[Trusted Firmware-A](https://www.trustedfirmware.org)** (BSD-3-Clause): the
  boot firmware of the handheld image.

The code and the assets of RomakaseOS are under the **MIT licence**. See
[`LICENSE`](LICENSE).

Made by Bjarne Oeverli. Follow [@iamdothash](https://x.com/iamdothash) on X
for updates.
