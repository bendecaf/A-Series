# A-Series: technical details

Everything about building, running and the emulation itself.  [README.md](README.md) is the short overview; `docs/FINDINGS.md` has
everything read from the firmware so far.

## Overview

Yamaha A4000 sampler: SH7043A + SWP30B.  The A5000 adds a second SH7043A (the slave processor) with its own SWP30B behind a dual-port
memory.  The CPU and its on-chip peripherals come from S-MU2000 (`third_party/s-mu2000`, BSD-3-Clause, a few
small changes listed in `third_party/PATCHES.md`); the board (`src/a4000.cpp`) is new.  The SED1335 LCD model, the PNG writer, the
WebSocket server, the MIDI ports (`src/rs7000lcd`) and the audio output (`src/rs7000swp`) are from the RS7007 project; the one change
to them is marked "A4000 change" in `ws_server.cpp` (whole frames are handed on as they arrive, for uploads).

**Nothing of Yamaha's is here.**  The firmware (`0475mst1.pgm`, or the decoded image) is given at run time and stays on your disk; `.gitignore`
excludes `*.pgm` and `*.bin`.  The A4000 needs only the master file; the A5000 needs the slave processor's `0475slv1.pgm` as well.

**The name.**  Up to m29 the project was `a4000emu` (zips `a4000emu-mNN`, the page `a4004_ui-mNN`, `build/a4000`), from m30 to m39
A5005 (zips `a5005-mNN`, the page `a5005_ui-mNN`, `build/a5005`, the plug-in `A5005.vst3`); it is now A-Series: zips `aseries-mNN`,
the page `aseries_ui-mNN`, `build/aseries`, `build/aseries_boot`, `web/aseries_*.js`, the plug-in `A-Series.vst3`.  `update_aseries.sh`
renames an existing `a5005` (or `a4000emu`) folder to `aseries` (your firmware, EEPROM and disk files go with it) and still finds an
older `a5005_ui-mNN` or `a4004_ui-mNN` page.  Setup's settings move to `aseries/aseries.settings` (the old `a5005/a5005.settings`, else
`a4000emu/a4000.settings`, is read until then); the plug-in's move from `%APPDATA%\A5005` to `%APPDATA%\A-Series` (copied over once,
the EEPROMs too), and projects saved with the A5005 plug-in still load (same plug-in ID).  "A4000" / "A5000" below are Yamaha's
machines; the A4004 (blue) and A5005 (black) are the panel's two looks.

## Play it: the native emulator with the panel in your browser

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
build/aseries 0475mst1.pgm 0475slv1.pgm --panel-html aseries_ui.html --open      # or open http://localhost:8765/ yourself
build/aseries 0475mst1.pgm --model a4000 --panel-html aseries_ui.html --open        # the A4000 only
```

`build/aseries` runs the A4000 in real time and serves your A-Series panel page over HTTP + WebSocket, the way RS7007's `rs7000_boot
--panel-port` does (its server, audio and MIDI-port code are in `src/rs7000lcd` and `src/rs7000swp`).  It puts a small client
(`web/aseries_ws.js` + `web/aseries_vdisk.js`, built into the program) into the page: panel actions go to the emulator as short text
commands, the LCD, the LEDs and the sound come back.  The client draws the main LCD itself, the way RS7007 draws its LCD (its
colours, contrast / hue / INV curve from the panel's Main LCD look, and the dot grid: lines 1/8 of the dot pitch, area-averaged at the
size the LCD is shown in device pixels), over whatever the panel page draws, so any version of the page looks the same (it takes the place of the page's dot matrix, which
the m17 page insets in the LCD window with a 1 % blank margin).  The grid
shows from about 2 device pixels per dot (the panel's LCD is about 1.3 at 100 % zoom on a 1400-pixel-wide window).  Under WSL2, open the page in Windows' browser (`--open` does that); WSL2
forwards localhost.  Ctrl+C stops it and saves the settings EEPROM.

* **Sound** goes to the page by default (Web Audio in the browser: under WSL2 that is Windows' own audio, without the 0.5-1 s delay of
  WSLg's PulseAudio); click the page once to let it start.  `--audio pulse[:SINK]`, `--audio cmd:COMMAND` (raw S16LE stereo 44.1 kHz
  on its stdin), `--audio null`, `--audio-latency MS`; MASTER VOL sets the level either way.
* **Disks** on the command line: `--floppy IMG` (`--floppy-writeback` writes the A4000's changes back), `--scsi ID IMG`,
  `--cdrom ID IMG` (read from the file as needed, any size; what the A4000 saves on a hard-disk image goes into the file at once, as
  in the plug-in, unless the file is read-only).
  CD-ROM images: `.iso` / `.img` (2048-byte sectors), raw `.bin` / `.img` (2352-byte MODE1 or MODE2 sectors, found from the sync
  pattern), or a `.cue` sheet with its `.bin` / `.wav` files (several files, audio tracks, gaps).
* **INTERNAL**, as in the plug-in: a SCSI hard disk on id 1, always there: `INTERNAL.hds` next to the settings file (a second
  emulator running at once gets `INTERNAL 2.hds`, and so on), made the first time in the A4000's format with one partition "INTERNAL",
  ready to save to (DISK, F5, knob 1 to 1, MOUNT on), 256 MB or Setup's **New disk size** (1 GB at most).  What the A4000 saves goes
  into the file at once and is there at the next start.  **Back up** (the browser's DRIVES, or Setup) copies it into the library
  folder as `INTERNAL 2026-11-19 1432.hds`, which loads from FILES as a hard disk on SCSI 0; **New INTERNAL...** (Setup, click twice)
  backs it up and makes it again, empty.  `--scsi 1 IMG` puts that image there instead.
* **The library** (Setup's **Library folder**): one folder for floppy images, zips, hard-disk and CD images.  When the page is
  connected, its file browser shows the emulator's library instead of the page's own three views, as the plug-in does:
  * **FILES**: the library's folders and files, each with what it becomes (the footer: `-> FLOPPY`, `-> HARD DISK`, `-> CD-ROM, SCSI 4`);
    `*` marks what is in.  SELECT puts a file in or, when it is in, takes it out.  A floppy image goes in the floppy drive (a swap
    while another is in works as on the sampler: section 33); a hard-disk image on SCSI 0 and a CD image on SCSI 4, both together.
    A **zip** (or any other file) becomes a floppy when its files fit on one, `NAME.img` next to it holding what the A4000 saves,
    else a hard disk `NAME.hds` next to it on SCSI 0; the note says which, and next time the zip opens what was made from it.
  * **DRIVES**: `FD` the floppy (SELECT ejects), `HD0` the hard disk, `HD1` INTERNAL, Back up INTERNAL, a folder drive (SELECT
    writes it back now), `CD4` the CD-ROM (SELECT takes them out).
  The page's VIEW key (or a click on the title) switches between them.  Without the emulator the page keeps its own Floppy, Drive / CD
  Image and Folder Browsers.
* **A folder as a SCSI drive**: `--scsi-folder ID DIR`, or Setup's **Folder as SCSI drive** (a folder on the computer that runs the
  emulator, and its id: 2, 3, 5 or 6): the folder's files and subfolders become a FAT16 hard disk (8.3 names, as the A4000 shows them; its size is
  the files and 256 MB to spare, 128 MB to 2 GB, or what Setup's **New disk size** / `--scsi-size MB` says: 128 MB to 2 GB, more if
  the files need it; it is held in memory, and the A4000's Format puts at most 1 GB in a partition), mounted as usual (DISK, F5, the id, MOUNT on).  What the A4000 saves goes back into
  the folder: new and changed files, 3 s after it stops writing, when the drive is changed and when the emulator quits (**Write back
  now** in Setup does it at once).  A file keeps its own long name when it is written back; nothing in the folder is deleted.  The
  folder is read when the drive is attached: Apply in Setup again to see files added to it since.
  The A4000 saves only to a disk in its own format (what DISK, COMMAND, FORMAT writes), not to a FAT disk.  So:
  * a folder without A4000 volumes becomes a FAT16 disk: the A4000 loads and imports from it (WAV, AIFF, ...) but cannot save to it.
    Format it on the A4000 (DISK-Disk, COMMAND, FORMAT, EXEC, YES) to save to it: everything saved is then written back into the
    folder as `<volume>/SMPL`, `SBNK`, `SBAC`, `SEQU`, `PROG` folders with one file per sample, bank, program ... (names without
    their padding spaces; `/` and `%` in names as `%2F` and `%25`; a `*` kept by a Windows drive as U+F02A, or written "#Uf02a" by a zip
    tool, is read back as `*`).
  * a folder that holds such volume folders becomes a disk in the A4000's own format with those volumes on it, so the A4000 loads
    what it saved and saves to it again.  Other files in the folder are left off that disk (they stay in the folder).
  Nothing is deleted from the folder: what the A4000 deletes (or a SAVE with "All (wipe)" replaces) stays there and is on the disk
  again next time.  A file the A4000 split into more than four pieces is not written back yet (the note says which).
* **The emulator's controls** (connection and machine time, turbo, sample memory, sound, `.img`, boot log, save floppy, and its
  notes) are in the panel's Settings, under Emulator, on a page from m26 on (an older page shows them as a bar at the window's foot).
* **CD-ROMs from the page**: pick a `.cue`, `.bin`, `.iso`, `.cdr`, `.toast` or `.ccd` in the Drive / CD Image Browser or the Folder Browser
  and it goes on SCSI id 4.  A `.cue` takes the files it names from the same view (add them to the drive list too); a `.bin` with a
  `.cue` of the same name next to it uses the cue.  A `.img` is a CD-ROM when it holds raw CD sectors or ISO 9660, else a hard disk
  (id 0); the `.img` menu (Settings, Emulator) forces either.  Audio tracks are listed in the TOC; CD audio playback (REC-CDDACtrl) is not emulated.
  From the page: the floppy slot / Floppy Browser, the Drive / CD Image Browser (SCSI id 0, a CD-ROM image on id 4) and the Folder Browser
  work as in the browser-only build below; their files are sent to the emulator (a 64 MB image takes about 2 s).  Zips of disk files
  (A3000 / A4000 volumes) become floppies.  **save floppy** downloads the floppy after the A4000 wrote to it.
* **MIDI IN**: the Web MIDI input picked in the panel's Settings, and / or a host port with `--midi-in-port P` (`--midi-list`; Linux:
  ALSA raw MIDI, WSL2 has none by default).
* **A5000 / A4000**: the panel's Settings, Model (A5005 when the page is first opened) picks the machine: at once while it is still
  starting, else at the next Reset.  The A5000 needs the slave firmware `0475slv1.pgm` too, on the command line or with Load firmware
  in Settings (either file goes there; the emulator tells them apart).  `--model a4000|a5000` on the command line wins over the page.  The A5000 keeps its
  settings in `a5000_settings.eep`.  MIDI from the page and `--midi-in-port` go to MIDI IN A.
* **Setup...** (the panel's Settings, Media and firmware), as in the RS7007 plug-ins' Setup: the **firmware folder** (0475mst1.pgm,
  and 0475slv1.pgm for the A5005; used when no firmware is on the command line), the **library folder** (the file browser's FILES:
  read in place, no upload; a `.bin` uses the `.cue` next to it; an older settings file's image and floppy folders become it), the
  folder drive and its id, the **New disk size**, INTERNAL (where it is, Back up, New INTERNAL...), the **settings EEPROM file**,
  **write-back** of the A4000's changes into floppy images from the library (hard disks, INTERNAL and floppies made from zips always
  keep them), the computer's **MIDI IN** and **MIDI OUT** ports, **MIDI sync to host** (clock, Start / Continue / Stop and Song
  Position from MIDI IN reach the A4000; off: they are left out), the **audio output**, and sample memory, fast floppy and turbo at
  boot.  Folders are browsed on the computer that runs the emulator.  **Apply** saves the folders (a new firmware folder or EEPROM
  file restarts the machine), **Restart** is a cold boot, **Write back now** writes the floppy and the folder drive back.  Everything is kept in
  `~/.config/aseries/aseries.settings` (Windows: `%APPDATA%\aseries\aseries.settings`); command-line options win for that run.
* **MIDI OUT** (SCI1's transmit line, put back into bytes) goes to Setup's MIDI OUT port and to the Web MIDI output chosen in the
  panel's Settings, MIDI.
* **Floppy speed**: the floppy driver's 10 ms sleep after every controller byte is skipped, so a full disk loads in a few seconds
  instead of about a minute; `--real-floppy` keeps the original timing.
* **The AIEB1 I/O board** (`--aieb1`): its six assignable outputs and its digital output.  Samples whose Output is AsgnOut 1&2,
  3&4 or 5&6 (pan picks the side) or DIG&OPT leave the main output for the board's AS1-AS6 and DIGITAL / OPTICAL OUT;
  `--aieb1-wav F` records those 8 channels as one WAV, `--aieb1-monitor` also mixes AS1-AS6 into the main output (odd outputs
  left, even right) to hear them.  The digital inputs are not emulated (section 30).
* **ASSIGNABLE OUT L/R** (the sampler's own second jack pair): samples whose Output is AsgnOut L&R come out of the chip's second
  DAC pair, which the server mixes into the main output (the plug-in can keep it apart: Multiple Audio Out).
* **Power, Reset, firmware**: from the panel's Settings / toolbar; firmware can also be loaded from the page.  `--simm MB` (default
  128), the page's memory menu (at the next Reset), `--eeprom FILE` (default `a4000_settings.eep`), `--port`, `--host` (default 127.0.0.1),
  `--no-turbo` (the first 12 s of every boot otherwise run as fast as possible).
* **The editor** under the panel (web/aseries_editor.js, built in): **Read memory** lists the samples and sample banks in memory and
  the programs; pick a program to see its samples on a keyboard map (keys across, velocity up; overlapping zones are layers).
  Drag a zone's edges to change its key or velocity range, drag the zone to move it (its original key moves with it), click it to
  edit every sample parameter (mapping, pitch, filter, amplitude, LFO, wave, outputs, controls) and the program's offsets for it.
  Drag a sample or a bank from the lists onto the map to put it in the program; **Remove from program** (or Delete) takes it out.
  **Whole program** has the program's own settings: level, transpose, portamento, the effect connection (Program), the effects with
  every parameter of each type, named as on the sampler's screen (Effects), the program LFO and step wave, the four program controls, the
  AD input and the per-channel MIDI switches.  Choices show their names (filter, EQ and effect types, outputs, loop modes, control
  functions, ...) and values their units where the sampler shows them (Hz, dB, ms, D=W ...).
  Drop WAV or AIFF files (8-32 bit; a stereo file becomes a stereo sample; a WAV loop is kept) on the map to bring them in: one
  file covers the keyboard with its root where it was dropped, several go one key each from there.  The files go the A4000's own
  way, through DISK, Import: the editor writes them as 16-bit WAVs onto a small FAT16 disk at a free SCSI id (the highest free of
  6, 5, 3, 2: Import takes the last drive), mounts it, imports each file and takes the disk away again (docs/FINDINGS.md 22), so a sample is named after the first 8 letters and digits of its file
  ("Kick A.wav" becomes KICKA).  It takes about 5-8 s whatever the length (a 2 s stereo file included); leave the panel alone
  meanwhile (the sound pauses too), the editor is pressing its keys.  Click the keys under the map to play.  Reading and editing use the firmware's own
  SysEx (docs/FINDINGS.md 21); meanwhile MIDI port A runs 8 times faster and its MIDI OUT goes to the editor only.

## Play it in a DAW: the plug-ins (VST3, CLAP and AU; Windows, macOS, Linux)

`plugin/` makes A-Series an instrument plug-in (JUCE 7), the way RS7007's is made, for the same formats and platforms:

| Platform | Formats | Built with |
|---|---|---|
| Windows (x64) | `A-Series.vst3`, `A-Series.clap` | clang + MinGW-w64, cross-built on Linux / WSL |
| macOS 11+ (Apple silicon and Intel, universal) | `A-Series.component` (AU), `A-Series.vst3`, `A-Series.clap` | Xcode |
| Linux (x86-64) | `A-Series.vst3`, `A-Series.clap` | clang + lld |

CLAP comes from free-audio's clap-juce-extensions (`-DASERIES_CLAP=ON`; it is downloaded, or `-DASERIES_CLAP_EXT_DIR=<a checkout
with its submodules>`), wrapping the same processor and editor.  JUCE 7.0.12 is downloaded too, or `-DASERIES_JUCE_DIR=<a JUCE 7 checkout>`.

**Putting the repository on GitHub**: `bash scripts/prepare_github.sh -r https://github.com/OWNER/A-Series.git` checks the folder
(no firmware, dumps, samples, disk images, zips, `web/aseries.wasm` or other build output, nothing over 2 MB; the workflow and the
licences there; Settings' GitHub link and the CLAP id against the repository's address), makes or reuses the git repository, sets
`origin` and commits; `--push` pushes, `--tag` tags `v<version>` too (which builds the release), `--check` only checks.  Pushing
with a token over https needs its "workflow" scope.  `web/aseries.wasm` is not in the repository: `web/build_wasm.sh` makes it.

**GitHub Actions** (`.github/workflows/plugins.yml`, as RS7007's): the "Plug-ins" workflow builds all three platforms and packs each
(`scripts/package_plugins.sh`: the plug-ins, `README.txt` and `SOURCE.txt` from `plugin/dist/`, the licences) as
`A-Series-<version>-<platform>.zip`.  Run it from the Actions tab (tick the platforms), or push a tag `v*`: then the zips are also
attached to that tag's release (a draft is made if there is none), and the tag's number (`v0.50.0` -> `0.50.0`) is the
plug-in's version.  The macOS job signs the bundles ad hoc and runs `auval` on the AU.  No firmware is involved anywhere.

By hand:

```
# Windows, from Linux / WSL
sudo apt install clang lld llvm mingw-w64 ninja-build cmake
cmake -S . -B build-win -G Ninja -DASERIES_PLUGIN=ON -DASERIES_CLAP=ON -DCMAKE_TOOLCHAIN_FILE=cmake/clang-mingw-w64-x86_64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-win --target ASeries_VST3 ASeries_CLAP
# Linux (JUCE's link-time optimisation needs LLVM's ar and lld with clang)
sudo apt install clang lld llvm ninja-build cmake libasound2-dev libx11-dev libxext-dev libxrandr-dev libxinerama-dev libxcursor-dev libfreetype-dev libfontconfig1-dev
cmake -S . -B build-linux -G Ninja -DASERIES_PLUGIN=ON -DASERIES_CLAP=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
      -DCMAKE_AR=/usr/bin/llvm-ar -DCMAKE_RANLIB=/usr/bin/llvm-ranlib -DCMAKE_MODULE_LINKER_FLAGS=-fuse-ld=lld
cmake --build build-linux --target ASeries_VST3 ASeries_CLAP
# macOS
cmake -S . -B build-mac -G Xcode -DASERIES_PLUGIN=ON -DASERIES_CLAP=ON "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
cmake --build build-mac --config Release --target ASeries_AU ASeries_VST3 ASeries_CLAP
# -> <build>/plugin/ASeries_artefacts/Release/{VST3/A-Series.vst3, CLAP/A-Series.clap, AU/A-Series.component}
```

On Windows clang targets `x86_64-w64-mingw32` with MinGW-w64's headers and runtime and links with lld, everything static: the
plug-ins need no DLLs.  On Linux libstdc++ and libgcc are linked in.  Install: Windows `C:\Program Files\Common Files\VST3\` and
`...\CLAP\`; macOS `~/Library/Audio/Plug-Ins/Components`, `VST3`, `CLAP` (then `xattr -dr com.apple.quarantine` on each: they are
signed ad hoc, not notarised); Linux `~/.vst3/` and `~/.clap/`.  It shows as the instrument "A-Series" (stereo out, five more
stereo outputs for Multiple Audio Out, MIDI in and out).  The settings file, the EEPROMs and INTERNAL are in one folder:
`%APPDATA%\A-Series` (Windows), `~/Library/Application Support/A-Series` (macOS), `~/A-Series` (Linux).

The window is the front panel and nothing else, borderless: the panel's plate fills the whole window, edge to edge (no outline, no
background around it, square corners), and the window keeps the
panel's proportions when you resize it (900-3200 px wide; the width is saved with the project).  It is drawn natively (no web view):
the panel artwork is the page's own, captured by `tools/capture_plugin_art.js` into `plugin/assets` and drawn with lunasvg
(`third_party/lunasvg`, MIT); the LCD dot matrix, the LEDs, the encoders, the volume knobs and the file browser display are drawn by
the plug-in as the page draws them.  Everything is drawn at the screen's own resolution (with Windows display scaling at 150 % or
200 %, the artwork and the LCD are made at 1.5 or 2 times the window's size, as RS7007's panel is), so nothing is stretched.  The same gestures as the page: click the keys, drag or scroll on the encoders (a click pushes
one), drag the knobs; keys 1-6 F1-F6, C / A / S COMMAND / ASSIGNABLE / AUDITION, P / E / R / D / U PLAY..UTILITY, arrows and Enter
for the file browser.

The EDITOR rocker opens the editor in its own window, as RS7007's Piano Roll: resizable, over the host's windows, closed with its
close button or the rocker again.  It is drawn at the panel's scale (the plug-in's width / 1400) times its Size menu (75-300 %, next
to Read memory), so it grows with the panel; the project keeps whether it is open, where it is, its size and Size.  It is the page's editor (programs and samples, the keyboard map, every sample parameter, the program's settings
and effects, WAV / AIFF files dropped on the map) drawn with JUCE: `plugin/source/EditorModel.cpp` talks to the firmware the way
`web/aseries_editor.js` does (the same SysEx; MIDI port A 8 times faster, Bulk Protect off and the bulk box confirmed while it
transfers, and its replies kept from the host's MIDI OUT), and `EditorView.cpp` draws it.  The parameter, effect and value tables come
from the page's editor: `node tools/gen_editor_data.js web/aseries_editor.js plugin/source/EditorData.inc` after changing them there.
Dropped files go in as on the page, through a FAT16 transfer disk on a free SCSI id (5, else 3, 6, 2) and the firmware's DISK,
Import; in the plug-in the key script runs in real time, so leave the panel alone for those few seconds.  The transfer disk is there
only for the import: it is unmounted and leaves the bus afterwards.

**The file browser** has two pages (VIEW):

* **FILES**: the **library folder** (Settings) and its subfolders (`..` goes up), everything in it tagged with what it is: `FD` a
  floppy image, `ZIP`, `CD` a CD image, `HD` a hard-disk image, `WAV` / `AIF` / `FILE` anything else, `DIR` a folder; `RECENT` (at
  the top) holds the floppies inserted from anywhere (Settings' Floppy Manager).  The footer says what SELECT will do with the line
  (`-> FLOPPY`, `-> HARD DISK`, `-> CD-ROM, SCSI 4`); `*` marks what is in.  SELECT: a floppy image into the drive; a CD image on SCSI 4;
  a hard-disk image on SCSI 0 (the A4000's writes go into the file at once); **a zip** (an A3000 / A4000 volume: the files beside
  YAMAHA.SYM; else all) **or any other file** (a WAV, say) as a floppy made of its files when they fit, its changes saved to
  `NAME.img` beside it, or, when they do not, as a hard-disk image `NAME.hds` made beside it and put on SCSI 0.  The zip itself is
  never changed; once `NAME.img` / `NAME.hds` is there, the zip loads from it (with what the A4000 saved).  SELECT on something that
  is in takes it out.
* **DRIVES**: what is where: `FD` the floppy (SELECT ejects), `HD0` the hard-disk image, `HD1` **INTERNAL**, "Back up INTERNAL",
  the folder drive (`HD2` .. on its id; SELECT writes it back now), `CD4` the CD-ROM image.

**INTERNAL** is the plug-in's own SCSI hard disk on id 1, always there: a file in the settings folder (`INTERNAL.hds`; with several
instances open at once, the second has `INTERNAL 2.hds` and so on, and a project keeps its number), made the first time the sampler
starts in the A4000's format (one partition "INTERNAL", ready to save to: DISK, F5, knob 1 to 1, knob 2 MOUNT on), 256 MB or the
"New disk" size of Settings (1 GB at most).  What the A4000 writes goes into the file at once.  "Back up INTERNAL" (DRIVES, or
Settings) copies it into the library folder as `INTERNAL 2026-11-19 1432.hds`, which loads from FILES as a hard disk on SCSI 0;
"New INTERNAL..." in Settings backs it up and makes it again, empty.  So no SCSI disk of the plug-in loses what is saved to it: the
hard-disk images, INTERNAL and the folder drive all keep it.

Loading is fast: while a disk moves data (a load: 16 KB or more in a burst, so a drive's occasional polls do not pause the sound; and while the editor reads the sampler's memory or brings files in) the machine runs as
fast as the computer allows and its sound pauses; Settings' "Load from disks as fast as possible" turns it off (build/aseries:
`--no-fast-load`).  The emulator also skips the time the firmware spends in its idle loop instead of running it, so everything costs
far less CPU (docs/FINDINGS.md 29).

SETTINGS (under REC VOL) opens Settings in its own window over the host (drawn at the panel's scale, as the editor), which opens by
itself the first time; its size is its own: **Size** (75-300 %, on the Displays line) scales it as the editor's Size does, and dragging
its corner changes the size too, in any direction, whatever the panel's size.  From the top: **Displays**, the LCD's and the File Browser's look as the page's Settings and RS7007's LCD
Contrast (Contrast, Hue 0-90 once round the colour circle and 90-100 to white, INV and Reset, live, saved with the project; the
colours are the page's, `plugin/source/LcdLook.h`); **Machine**, Select A4004 / A5005 (the A4000 with the A4004's blue panel, or the
A5000 with the A5005's black one; the sampler restarts) and the sample memory; the **Floppy Manager** as on the page (Insert floppy
image... from anywhere, which also puts it in the file browser's RECENT; Eject; Clear library, which empties RECENT again, the files
stay); **Options** (writing changes back into floppy image files - hard-disk images always keep them -, the fast boot, fast loading,
and **Multiple Audio Out**; at once); and **Folders and disks**: the firmware folder (`0475mst1.pgm`, and `0475slv1.pgm` for the A5000;
decoded `.bin` images too), the **library folder** (the file browser's FILES; INTERNAL's backups go there), a folder as a SCSI hard
disk (its id: 2, 3, 5 or 6), the **New disk** size (INTERNAL when it is made: Auto = 256 MB, at most 1 GB; the folder drive: Auto = its
files and 256 MB to spare, or 128 MB to 2 GB, held in memory; the A4000's Format puts at most 1 GB in a partition), "Apply folders and
restart", and INTERNAL (where it is, Back up, New INTERNAL...); at the bottom **Reset Emulator**, then **A-Series on GitHub**
(`ASERIES_HOMEPAGE` in plugin/CMakeLists.txt) and the format and version of this instance, e.g. "A-Series VST3 0.51.0", as RS7007's
menu.  (No "Write back now": the folder drive goes back into its folder by itself, 3 s after the A4000's last write.)  A folder drive the A4000 formats stays formatted: the folder gets
`A4000 DISK.txt` (delete it to make the folder a FAT disk again).  A floppy picked in the file browser while another is in goes in as on the sampler (the drive empty for a moment, so the
sampler lets go of the old one) and, in DISK mode, DISK is pressed once so the page shows it (docs/FINDINGS.md 33).
Settings are shared by every instance and project (`A-Series.settings` in the folder above, the EEPROMs and INTERNAL next to it).  The project keeps the volume
knobs, the window's width, the floppy (or the zip it was made from), the hard-disk and CD images that were in, and its INTERNAL.  MIDI from the host goes to MIDI IN A and MIDI OUT A comes back
to the host.  The machine runs in the audio thread at 44.1 kHz, as far as each block needs, and is resampled to the host's rate; each MIDI event goes
in at its own sample of the block (a note sounds 1 ms after its place, the sampler's own time: docs/FINDINGS.md 32); when the host
stops calling (no transport, no audio device) a background thread keeps it running in real time, so the panel stays alive.

**Multiple Audio Out** (Settings, Options: Disable / Enable) fits the AIEB1 I/O board (as `--aieb1`) and gives the plug-in five more
stereo outputs beside the main one: **AS1-AS2**, **AS3-AS4**, **AS5-AS6**, **Digital Out** (DIG&OPT) and **AsgnOut L&R** (the
sampler's own ASSIGNABLE OUT L/R jacks), as RS7007's.  A sample whose Output is AsgnOut 1&2 / 3&4 / 5&6, DIG&OPT or AsgnOut L&R then
comes out there instead of the main output, at the main output's level (MASTER VOLUME does not act on them, as on the sampler).
Disabled, AsgnOut L&R is mixed into the main output and the board's outputs are not heard.  It takes effect at once, without a restart (the A4000's firmware routes the outputs whether a board is fitted or not);
the outputs are there in the host either way and stay silent while it is off, and most hosts need them switched on in their routing
(they start disabled).  It is kept with the project and as the default for new instances.  On the A5000 the second chip's voices reach
every output too (docs/FINDINGS.md 30).

`plugin/tests/clap_host.cpp` (Linux, `-DASERIES_PLUGIN_TESTS=ON -DASERIES_CLAP=ON`, target `aseries_clap_host`) loads
`A-Series.clap` with only the CLAP headers and checks what a host relies on: the descriptor, the note and audio ports, the editor
(X11), playing notes, the state into a second instance.
`plugin/tests/vst3_host.cpp` (`-DASERIES_PLUGIN_TESTS=ON`, target `aseries_vst3_host`) loads the `.vst3` the way a host does (under
Wine on Linux too), boots it, renders a WAV with notes, shows the editor and saves and reloads the state.  `ASERIES_LOG=1` prints the
plug-in's boot on stderr; `ASERIES_MULTI_OUT=1` turns Multiple Audio Out on and every output bus, and writes all 12 channels;
`ASERIES_SYSEX=HEX` sends SysEx at 1 s of the render; `ASERIES_LATENCY=N` plays N notes at random samples of their blocks and prints
the time from each to its sound, and the spread.

## Play it in a browser only (WebAssembly; not maintained for now)

```
web/build_wasm.sh                                   # clang + a WASI sysroot, no Emscripten (see the script for packages)
python3 web/make_page.py <aseries_ui.html> aseries.html # your panel page + the emulator, one file
```

Open `aseries.html` from disk and give it the firmware: **Load firmware…** in the panel's Settings, or drop
`0475mst1.pgm` on the page.  The boot runs in turbo for the first 12 s of machine time (about 5 s on a desktop), then in real time.  The
firmware is kept in the browser (IndexedDB) and the settings EEPROM in localStorage, so later visits only need POWER.

Panel: buttons, keys (F1-F6 = PROGRAM, SAMPLE, EASY EDIT, EFFECT, SETUP, CONTROL; P/E/R/D/U, C, A, S), the five encoders (drag or
scroll; **click = knob push**, or Shift+1..5).  Sound plays through Web Audio once the page has been clicked (the **sound** box; MASTER VOL
sets the level).  MIDI IN is the Web MIDI input picked in the panel's settings; samples answer on the channel set by Rch ASSIGN
(PLAY-SmpSel, knob 4).  The **memory** menu picks the SIMMs (4 MB on the board, 36, 68 or 128 MB; at the next Reset).  **log** shows the boot text.
Power is in the panel's Settings (the SETTINGS button under REC VOL opens them; the EDITOR rocker shows or hides the editor).  The panel's A4004 / A5005 switch is read at each power-on or
Reset; only the A4000 is emulated so far, so an A5005 panel still runs an A4000.

Disks:

* **Floppy** (the slot, or the panel's Floppy Browser in its Gotek-style mode): raw 1.44 MB / 720 KB images; inserting and ejecting while
  running works (the A4000 looks at the drive when a DISK page needs it).  **save floppy** downloads the image after the A4000 wrote to it.
* **Drive / CD Image Browser** (or **SCSI disk…**): a hard-disk image goes on SCSI id 0, a CD-ROM image (`.iso`) on id 4, read from the file
  in slices, never copied whole.  DISK, F5 (DISK-Disk), knob 2 to the id, knob 3 MOUNT on.  **save SCSI** downloads the image with the
  A4000's changes.
* **Zips**: a .zip of disk files given to the floppy slot, the floppy library or the folder browser becomes a FAT floppy (a FAT16 volume
  at SCSI id 5 when it is larger), keeping the 8.3 names; an A3000 / A4000 volume (with `YAMAHA.SYM`) in the drive at power-on is loaded
  by the A4000 by itself (docs/FINDINGS.md section 15).
* **Folder Browser**: picking a file in a local folder puts a floppy or disk image in the drive or on the bus; any other file (WAV, AIFF ...)
  is put on a FAT floppy made for it (a FAT16 volume "FOLDER" at SCSI id 5 when it is over 1.4 MB).  Load it with DISK, F6 (Import):
  knob 4 to the file, push knob 4, knob 5 = YES.

`web/aseries_core.js` is the same core for Node or a Web Worker (`ASeriesCore.load(wasmBytes)` -> `init`, `run(ms)`, `key`, `encoder`, `frame`,
`leds`, `audio`, `midi`, `insertDisk`, `attachScsi` / `attachScsiHost`); `web/aseries_vdisk.js` makes the FAT images and the slice reader.

## Command-line runner

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
build/aseries_boot <firmware.pgm | decoded.bin> --seconds 12 --dip 00 --eeprom settings.eep --lcd lcd.png
```
`--script` steps (comma separated): key names, `KEY+` / `KEY-` (hold / let go), `En:d` (encoder), `Wms`, `Mhex` (MIDI IN bytes),
`I:file` (MIDI IN from a file, run until it is all received), `S:file.png` (LCD), `D:file` (master SRAM + DRAM dump), `P:addr=val`
(poke a byte, hex); `--midi-speed N` runs MIDI port A N times faster, `--midi-out FILE` keeps every MIDI OUT byte.

Options: `--seconds S`, `--dip HEX` (the byte at 0x00F80003), `--eeprom FILE`, `--lcd FILE.png`, `--press ROW BIT` / `--turn ENC DELTA` with
`--settle S` (one panel action after the run), `--keyscan DIR` (press every matrix bit, one PNG each), `--slave 0475slv1.pgm` (the A5000 with its
slave processor; `--slave-uart` with `--slave-dip 08` shows the slave's DBUG+ monitor text), `--a5000` (the A5000's dual-port memory with a
stand-in for the slave, which stops at "init TGM"), `--services`, `--dpm`, `--jumps N` with `--ignore LO HI`, `--dump-onchip`, `--hz N`, `--jit`.
`--wav FILE` (record the SWP30B's output), `--simm MB` (0, 32, 64, 128 = default), `--real-floppy`, `--no-sound`, `--floppy IMG`, `--insert IMG` (after the boot run), `--scsi ID IMG`, `--cdrom ID IMG`, `--script "DISK,F5,E2:1,W500,M903C64,F6/1000,S:lcd.png"` (keys, encoder steps, waits, MIDI IN bytes, a key held for a time, the LCD now), `--aieb1`, `--aieb1-wav F`, `--aieb1-monitor` (the AIEB1 I/O board, as for build/aseries), in `--script` `FD:IMAGE` / `EJECT` (a floppy in / out now, as a host does) and `L:N[:KEY[:CH]]` (MIDI-to-sound
time of N notes, and its spread), `--dpm-after MS`, `--dump-dram FILE`, `--monitor-at MS KEYS` (the firmware's DBUG+ monitor; needs `--dip 0C`; `|` = Enter), `--serial TEXT`.
Environment `SWP_WLOG` (wave-memory sessions), `A4K_FDC`, `A4K_PNL`, `A4K_SCSI`, `A4K_SWP`, `A4K_DBG` print traces of those devices; `A4K_PROF=from,to` profiles the PC (by 256-byte page; `A4K_PROF_FINE=1` by instruction);
`A4K_WATCH=addr,len` logs writes to a DRAM range; `A4K_TRACEPC=addr,...` prints registers at those PCs (`A4K_STRACEPC` on the slave);
`A4K_SPF` traces the SPF (0x880000); `A4K_SLAVE_TTY=1` copies the slave's UART text to stderr, `A4K_SLAVE_LEVEL=1` prints the slave chip's
output levels, `A4K_NO_MELI=1` leaves the slave's voices out; `A4K_MEGDUMP=PREFIX` writes both chips' MEG programs and mixer at exit.

## Status

| | |
|---|---|
| CPU, kernel, console text | done (the console hook at 0x1705F0 records the boot text) |
| Model detection | A4000: nothing at 0x400000, so the firmware picks the A4000 names and logo (docs/FINDINGS.md section 9) |
| A5000 | the slave SH7043A runs 0475slv1, the dual-port memory with its two mailbox interrupts, the slave's SWP30B into the master's mixer: "SYNC NEGO DONE", 126 voices (section 16) |
| Record input (SPF, 0x880000) | the REC pages and recording work; the input is silence for now (section 17) |
| LCD | SED1335, 320 x 80: splash, main screens |
| Front panel | 19 keys (3-row matrix at 0xA00000), 5 encoders (0xA00001 / 0xA00003), 14 button LEDs (0xB80000) - section 10 |
| Settings EEPROM | 24LC32 on port E, kept between runs |
| Floppy | HD63266 (uPD765 command set) + raw 1440 / 720 / 1200 / 1232 KB images, DMA, PC-type drive (READY always on, DSKCHG latch); FAT disks mount, also when inserted while running (sections 11, 14) |
| SCSI | MB89352 at 0x800000 + disk / CD-ROM targets, in memory or read on demand with a write overlay: hard-disk images mount (DISK, F5, knob 3 = MOUNT) and show their volume; CD formats untested (section 12) |
| Import | DISK-Import loads WAV files from a floppy or SCSI volume (section 14) |
| CD-ROM images | `.iso`, raw `.bin` / `.img`, `.cue` sheets (data + audio tracks): a FAT volume on any of them mounts and imports (section 19) |
| IDE (CD-ROM) | 0xC80000 / 0xD00000, empty bus |
| SWP30B (0xD80000), audio | RS7007's SWP30 core: voices, wave-memory port, sample memory (4 MB + SIMMs), 44.1 kHz stereo out; MIDI IN plays samples (section 13) |
| AIEB1 I/O board | `--aieb1`: AS1-AS6 = MELO 8-13, DIGITAL OUT = MELO 14/15, as measured through a sample's Output, at StereoOut's level; the A5000's slave chip's AsgnOut 3&4, 5&6, DIG&OPT from its own outputs; 8-channel WAV, monitor mix; digital inputs open (section 30) |
| ASSIGNABLE OUT L/R | the chip's second DAC pair; mixed into the main output, or the plug-in's AsgnOut L&R output with Multiple Audio Out (section 30) |
| Boot block | not dumped: the application's vector table is copied to address 0, the reset PC goes through a jump at 0x400 (`BOOT:` prints nothing) |

`docs/FINDINGS.md` has everything read from the firmware so far; `tools/dis_sh2.py` and `tools/xref.py` are the helpers.
Tests: `ctest --test-dir build` (the SCSI block store, the AIEB1's outputs and WAV, and the FAT images with Node).
