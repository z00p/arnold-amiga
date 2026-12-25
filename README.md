# Arnold for Amiga

Amstrad CPC 6128 Plus / GX4000 and CPC 464/664/6128 emulator for AGA Amigas with a 68040 or better: an A1200
with a PiStorm32 (Emu68) or a 68040/68060 card. It is a port of Kevin Thacker's
**Arnold** to 68k AmigaOS 3.x, with the front end modelled on AmiMSX. GPL-2.0.

Arnold is (c) Kevin Thacker. The port starts from rofl0r's GitHub mirror of Arnold
(https://github.com/rofl0r/arnold, master at e5dce08). Kevin has given the port his blessing
and asked for it to keep the Arnold name.

## What works

- CPC Plus / GX4000 cartridges (.cpr), disks (.dsk and extended .dsk, with BASIC and AMSDOS
  from the Plus system cartridge) and snapshots (.sna).
- Models: CPC 464, 664 and 6128 (booting to BASIC from their own system ROMs), 6128 Plus and
  GX4000, picked in the menu's Settings box.
- PAL and NTSC: Video mode Auto/PAL/NTSC; on a 60 Hz NTSC display the CPC still runs at its
  own 50 Hz (frames timed from the E-clock, Paula at the matching rate), or follows the display
  if you prefer. The menu fits a 200-line NTSC screen.
- Full speed with sound on a PiStorm A1200, including Sonic GX at 50 fps without frame skip
  (see What to expect); the hot code is shaped for Emu68 and built with a recorded profile. Fast vertical scrolling moves the picture in a taller chip RAM buffer
  (about 0.5 MB more chip RAM; `NOVSHIFT` turns it off). Paula sound (8-bit stereo) or AHI. Frame skip for slower
  machines, with every drawn frame exact.
- Menu on Help: media, sound, screen mode, full height (`TALL`, all 272 lines), wide (`WIDE`, 362 of the 384 columns), frame skip,
  joystick-from-keyboard, per-game settings (also for disk games), keyboard map, IFF and PNG
  screenshots. Workbench presets with ToolTypes. Per-game key remap (`REMAP=RSHIFT:M`; a
  remapped key gives only its new key, so Right Shift then no longer works as Shift), with a
  key-map editor and presets in the Controls menu.
- Joystick in port 2 (and port 1 for a second player), two-button and CD32 pads, keyboard as joystick (joy keys mode 3: X / Space
  are fire 1, for R-Type's beam).
- RTG screen (experimental, `RTG`): on an RTG board with an 8-bit mode (the PiStorm's VideoCore,
  WinUAE's uaegfx) the emulation and the menu show on an RTG screen instead of AGA, with optional
  scanlines (`SCANLINES=`: Hard 25/50/75%, Blended light/normal/strong; on a PiStorm at 960x540,
  exactly half of its 1080p output). The RTG icon starts there with Hard 50%; N in the
  menu cycles the scanline options. Frames are written just after the display's vertical blank, so
  there is no tearing (`RTGVBL=0` for the old immediate writes). Off by default: the AGA screen is
  unchanged.
- Auto-start disks (2.3): after Power ON or Reset with a disk in drive A on a 664, 6128 or Plus,
  Arnold types the command that starts it (`RUN"` with the program, or `|CPM`; f1 first on the Plus),
  picked from the disk's directory the way the Windows Arnold does. A disk with no clear program
  stays at BASIC. Options menu, `AUTODISK=0|1`, on by default. Started from a launcher such as Lupa
  (`ONEGAME`), a disk game now starts by itself, as tape games already did.
- File requesters (2.3): Insert cartridge lists only cartridges, the disk requesters only disk images
  (.dsk, .edsk, .dif) and Insert tape only tapes (.cdt, .tzx); `#?` in the Pattern field lists every
  file. The first time, each opens in its own drawer beside the programs (`carts`, `disks`,
  `tapes`), or where `CARTDIR=`, `DISKDIR=` and `TAPEDIR=` say.
- Sound menu (2.3): Sound On, Sound tone, Sound Output (Paula, the default, or AHI) and AHI Mode
  (Pick AHI Mode... or Automatic), on the AGA and RTG screens; `AHIMODE=OFF|AUTO|<mode ID>`. AHI plays
  on an AHI sound card or the PiStorm's HDMI audio (16-bit stereo) and needs a 68040 or 68060. The
  old HDMI sound item is now Sound Output AHI in the HDMI low latency mode (`HDMISOUND=1` and old
  prefs files still work). AHI on the AGA screen with the PiStorm's HDMI sound is untested: it's only
  heard if the AGA picture also goes out through that HDMI.
- Big RTG menu (2.2): on a 1080p or 720p RTG output the menu opens at 1920x1080 or 1280x720 with
  whole-number scaling, so text and pictures stay sharp (`BIGMENU=0` for the classic menu). From 2.3 it
  fills the whole width of the screen and shows file extensions (`BIGMENU=4:3` for the 2.2 layout).
- RTG screen mode for play (2.2): Display > RTG mode > Pick mode... or `RTGMODE=AUTO|<w>x<h>|$<ModeID>`;
  Save Prefs keeps it.
- Two players (2.2): a joystick or pad in Amiga port 1 is the CPC's second joystick
  (`PAD2=NONE|JOYSTICK|CD32|KTRL`). From 2.3 the menu calls the two ports Joy port and Mouse port,
  as on the Amiga's case (Pad 1 and Pad 2 before).
- Game settings database (`Games.db` in the drawer): settings for known games (wide, full height,
  key remap, joy keys), found by the CRC-32 of the cartridge, disk or tape; a game's own
  Save for game settings always win.

Disks: changes a program makes (SAVE, high scores, FORMAT) are written back to the .dsk
file, with the original kept once as `<name>.dsk.bak` (option "Write disks back",
`DISKWRITE=0` to turn it off).

Save states (1.4): four slots per game (Project menu, or Left Amiga + F1-F4 to save and Right
Amiga + F1-F4 to load while playing), in `PROGDIR:States/<game>.<id>.<slot>.sna`
(`<id>` = the game file's CRC-32, from 2.6; older states still load). A state holds the
whole machine, and the game goes on exactly where it was, to the frame and to the sample (proved
by an automated test that compares every frame and the sound of a resumed run with an
uninterrupted one). The files are standard .sna v3 snapshots with an extra Arnold block (other
emulators can read the RAM and registers). Every inserted disk is kept in the state, so a state
never needs a disk; a state for another cartridge or model is refused with a message and nothing
changes. The hotkeys show a short message ("Saved 1", "Loaded 1" or why not) for about 2 s.

Tapes: .cdt (TZX) images load on every model, with fast tape loading (`FASTTAPE`) that leaves
the machine exactly as at real speed, and an optional tape loading sound at real speed
(`TAPESOUND`, off by default). Auto-start tapes (1.5; Options menu, `AUTOTAPE=0|1`, on by
default): after Power ON Arnold types the load command (`RUN"` on a 464, `|TAPE` and `RUN"` on
a 664 or 6128, f1 first on the Plus) and presses a key at "Press PLAY then any key". Saving to
tape is not supported, and only .cdt images load (no .wav, .voc or .csw samples).

Less controller lag (1.8): Arnold reads the joystick again when the game reads it (`JOYREREAD=0|1`,
port 2, up to 4 times a frame) and ends each CPC frame at the CPC's own vertical sync
(`VSYNCCUT=0|1`); on the RTG screen each frame starts as late as it safely can (`LSMARGIN=us`,
4000 by default). On a PiStorm A1200 in Sonic GX, stick to picture fell from about 19 to 11-12 ms on
the RTG screen with HDMI sound and from about 24 to 19 ms on AGA; the CPC and its sound run exactly
the same either way. The RTG frame lock now flips between two pages instead of panning there and
back (`PANFLIP=0` for the old way). CPU timing: LD (HL),n, CPI/CPD and the repeating CPIR, CPDR,
INIR, INDR, OTIR and OTDR now take as long as on a real CPC; an instruction-by-instruction audit
(1876 tests) matches CPCEC on every count and I/O position. With Pad set to CD32, a plain two-button
pad's fire 2 no longer also presses fire 1. Save states made by 1.8 load in 1.7 and 1.7.1.

RTG frame lock and I/O timing (1.9): on the RTG screen with HDMI sound, some sessions had a
small hitch every second at first and then every 4 s: a timing check of the frame lock missed the
short gap between frames and held up the emulation for a whole frame. A missed check now waits in
the emulation's spare time, and the checks after it are spaced further apart. Plus raster
interrupts: writing a new interrupt line cancels one already waiting, as on a real Plus. Keyboard,
joystick, VSYNC and sound chip accesses now happen at their exact cycle (the VSYNC bit was seen
4 NOPs late). Save states are the same format as 1.8's.

Icons, CD32 pads and launchers (2.0): next to the program, `Arnold`, the drawer has two presets
as white cartridges, `AGA` (the AGA screen) and `RTG` (the RTG screen with Hard 50% scanlines); on a
68060 card Arnold starts the 68060 build, `Arnold-060`, by itself. The BigMig and PiStorm presets
are gone: BigMig (MiSTer) is no longer supported (1.9 stays on the Releases page). The old presets
stay if you unpack over 1.9 (delete them by hand).
CD32 pads are read the way FAmiga reads them (Afrotechmods; the CD32 kit in the emulator
developers' notes), and Pad has a third choice, "KTRL CD32+" (`PAD=KTRL`): the low clock, for pads
whose buttons don't all work, or flicker, with "CD32" (a KTRL CD32 needs it). Launchers: the same command words as AmiPCEngine, AmiGameBoy
and AmiMSX (`AGA` or `RTG`, `ONEGAME`, `MENU`, `PROFILE=AUTO|FAST|030`, `PREFS=`), the
machine-wide display choice `ENV:AmiEmu/Display` (AGA, RTG or AUTO) and return codes (0, 5 for a
fallback, 10 a game that can't be loaded, 20 no screen), so a launcher such as Lupa can start a
game in any of them the same way. With `ONEGAME`, Help quits to Workbench. The emulation is
unchanged; save states are the same format as 1.9's.

CD32 pad fix (1.7.1): with Pad set to CD32, the pad's buttons are read again. Built with
optimisation, the read lost the write that puts the pad in CD32 mode, so the buttons never came
through. Nothing else changed from 1.7.

Smoother frames and Sound tone (1.7): on the RTG screen with HDMI sound (or no sound) each frame is
timed to the display's refresh, so none is dropped or shown twice and the delay from joystick to
picture is steady (`RTGLOCK=0|1|2`, 1 by default; Paula can't follow the display, so with Paula the
frames keep the Amiga's clock unless `RTGLOCK=2`); an occasional black frame is gone. On the AGA
screen heavy frames get 4 ms more time (`LEAD=us`, 0 = off), and black pens share colour 0 again
while the border is black (core patch 0040), which wins back about half of 1.5's AGA slowdown.
"Sound tone" (Options menu; the Sound menu from 2.3; `TONE=BRIGHT|SOFT|WARM`) takes the edge off the CPC's sound on Paula and
HDMI alike, Soft by default; Arnold switches the Amiga's own audio filter off while Paula plays so
the two outputs sound the same, and puts it back on Help and Exit. 1.7 ships two builds,
`Arnold` (68040, PiStorm/Emu68) and `Arnold-060` (68060, BigMig).

HDMI sound (1.6): on a PiStorm with a Raspberry Pi 4 or CM4, the RTG screen can play its sound over
HDMI instead of Paula, as 16-bit stereo, through AHI and the emu68hdmi.audio driver (installed
separately; it is not part of Arnold). In 1.6 to 2.2 this was the Options menu's "HDMI sound (RTG
screen)", `HDMISOUND=0|1`; from 2.3 it is Sound Output AHI in the Sound menu. If another program has
the driver, the sound stays on Paula and the menu says so; Arnold tries again on each Continue. On
our A1200 and TV the HDMI sound landed nearer the picture than Paula's. Also in 1.6: save states
load again in the -040-Max and -060-Max builds (1.5's refused them on a PiStorm A1200).

Fast-forward (1.5): hold the ` key (left of 1) and the CPC runs as fast as the Amiga allows: no
50 Hz wait, about 10 pictures a second, no sound, and a ">>" symbol at the top left. The emulation
is exactly the same as at normal speed (only what is shown and heard changes), and on release it
goes straight back to real time with no catch-up.

Black (1.5): an Amiga's colour 0 also fills the screen surround in the border colour, so black
pens no longer share palette entry 0 (black parts of a picture vanished on a non-black border:
R-Type's Easter Egg logo). The on-screen messages use a pen below 128, so they show on 8-bit RTG
screens with scanlines too. Known issues are listed in the drawer's README.txt
(NTSC cropping of edge-drawn games).

Speed (1.4): lines that are not drawn (frame skip) no longer work out their Plus sprites, and the
I/O timing lead is tested before it is taken; both exact (every frame unchanged).

AGA display (1.3): only the bitplanes the picture uses are shown (chip RAM writes are faster, `NOBPU`
turns it off), and the once-a-second log lines are kept in memory and written when the display
closes (`HEARTBEAT` writes them at once). On a PiStorm, Sonic GX frames over 20 ms dropped from
15-19 to about 2 per run. `CHIPBENCH` times chip RAM writes (writes `chipbench.txt`).

## What to expect

Arnold for Amiga targets PiStorm/Emu68-class machines.

- **A1200 with a PiStorm32 CM4:** the games tested run at full speed (Sonic GX at 50 fps without
  frame skip, measured, springs included). On a real A1200 Sonic GX uses about 60% of the frame
  time. Use the `AGA` or `RTG` preset.
- **BigMig (MiSTer):** no longer supported from 2.0 (1.9 has the BigMig preset).
- **Real 68060 accelerator cards** have not been tested; expect games below full speed.
- **68030 machines** are too slow for games (1.6 had an `Arnold-030` build for trying BASIC).

## Download

The release zip holds the Amiga drawer (two builds, `Arnold` for the 68040 and `Arnold-060` for
the 68060, both soft-float), the `AGA` and `RTG` presets, the Plus system cartridge, the CPC 464/664/6128 system ROMs
and a user README. See the
Releases page. The RTG code uses the RTG display framework (rtgfw, MIT licence; its
licence text is `LICENSE-rtgfw` in the package and `arnold/src/amiga/rtgfw/LICENSE` here).

## Core fixes

The port found and fixed bugs in Arnold's core; they are in `patches/` as a series against
upstream, one patch each, so they can be taken independently:

- Plus horizontal soft scroll in modes 0 and 1 (the paletted renderer mixed neighbouring
  pixels' bits: Sonic GX scrambled, Ghosts'n Goblins GX at times).
- The programmable raster interrupt raised at HSYNC start, as on CPCEC (Sonic GX's split
  screens and palette changes).
- The 16-bit audio conversion (half of each block played at half speed).
- Frame skip restarting drawing mid-line.
- The DSK and EDSK loaders reading past short sectors (the N=6 / 6144-byte protection).
- The border in the paletted renderer, stuck at BASIC's blue for the whole session.
- The Z80's overflow flag after subtractions (compiled games' signed compares; Puzzle Bobble froze).
- The paletted renderer's 256 colours, never freed (corruption after a game or two).
- The Plus interrupt vector for the Gate Array's 52-line interrupt (Sonic GX's title and demo levels).
- Plus DMA interrupt handling (Sonic GX's Green Hill split glitch and frozen special stage).
- CRTC register writes at their I/O cycle instead of the start of the OUT instruction
  (Pinball Dreams lost its frame sync and crashed).
- Sound: the AY rendered with averaging (no aliasing), the envelope rate and hold shapes,
  the noise rate, the volume levels and unipolar output, the 16-bit lookup (crackle).
- Plus timing: ASIC register writes at their write cycle, DMA at the start of HSYNC.
- 80-track disk images: drive A was always a 43-track 3" drive, so 3.5" images stopped at
  track 42 (Pinball Dreams' Beat Box and Nightmare tables never loaded).
- Z80 instruction timing: LD (HL),n, CPI/CPD and the repeating block instructions (an
  opcode-by-opcode audit against CPCEC).
- PPI accesses (VSYNC bit, keyboard, tape, sound chip) at their I/O cycle, and a new Plus
  raster interrupt line cancelling a pending one (an I/O test cartridge against CPCEC).

Plus pixel-exact speed-ups for slow hosts (cell caching, run-based and deferred CRTC stepping,
HALT fast-forward, a compact palette, table-driven Plus soft scroll, transparent sprite rows
skipped, Plus sprites merged only where they cover the line and only at the pixels drawn), each with a `NO_x` define to switch it off.
`patches/README.txt` has the details.

## Layout

| Path | What |
|---|---|
| `arnold/src/cpc` | Arnold core with the port's changes (each marked "Amiga port") |
| `arnold/src/amiga` | AmigaOS host: AGA screen and c2p, RTG screen, Paula and AHI sound, menu, prefs, Games.db, Workbench, key scripts |
| `arnold/src/amiga/rtgfw` | The RTG display framework (vendored, MIT) |
| `arnold/src/headless` | Headless x86 host for pixel-exact checks, disk tests and WAV output |
| `patches/` | The changes as a patch series against upstream Arnold |
| `tools/` | Build and check scripts (below) |
| `tests/`, `run/Keys/` | Key scripts for the test runs |
| `winuae/` | WinUAE configs and driving scripts for the regression runs |

## Building

Amiga: bebbo's amiga-gcc (https://codeberg.org/bebbo/amiga-gcc) in `/opt/amiga`, then

    cd arnold/src/amiga && make TARGET=Arnold CPU=68040 OPT=-O2

or `bash tools/build_variants.sh` for all five builds.
The release binaries are also built with `-fno-function-cse -fno-unroll-loops -fno-peel-loops`
and a profile recorded in WinUAE (gcc `-fprofile-use`); without the profile the code is
the same, only laid out less well for Emu68 (Sonic GX about 2 ms a frame slower on a PiStorm).

PC checks need Linux with gcc (WSL works). `tools/headless_check.sh` compares pixel-exact
frame checksums of the working tree against a reference commit for every cartridge in
`run/carts`; every core change must keep it at "0 different". `tools/headless_skipcheck.sh`
checks that frame skip never changes a drawn frame; `tools/dsk_tests.py` tests the disk path
with generated disks. The test cartridges are not in the repo: the checks use the system
cartridge and whatever you put in `run/carts`.

## Credits

Arnold by Kevin Thacker. Amiga port by z00p, 2026. The GX4000 pixel-art icon and
the menu are the port's own. CPCEC by CNGSoft was the accuracy reference for the Plus fixes.
The CD32 pad reads ("CD32" and "KTRL CD32+") are FAmiga's, by Afrotechmods.
