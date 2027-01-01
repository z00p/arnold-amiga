Arnold for Amiga 2.6.1 - patch set and Amiga build
==================================================
1 January 2027.  Arnold (c) Kevin Thacker, GPL-2.0.  Amiga port by z00p.

This package holds the changes made to Arnold while porting it to 68k AmigaOS 3.x (AGA),
as patches against the upstream source, plus a ready-to-run Amiga build.

  patches/   59 patches (git format-patch) against rofl0r's GitHub mirror of Arnold,
             https://github.com/rofl0r/arnold, master at e5dce08
             ("fix prototype of LoadFile()", 4 Sep 2026)
  amiga/     the Amiga build: drawer Arnold with the program, icons, presets, the Plus
             system cartridge and a user README
  source/    the complete source of this build (the upstream tree with all 59 patches
             applied), for the GPL


Applying the patches
--------------------
  git clone https://github.com/rofl0r/arnold && cd arnold
  git checkout e5dce08
  git am /path/to/patches/*.patch

Each patch stands on its own and builds. Patches 1-56 touch only the core (src/cpc;
38 also adds savestate.o to src/objects.mak); 57 adds the RTG display framework
(src/amiga/rtgfw, MIT licence), 58 adds src/amiga and 59 adds src/headless. The core changes are all marked "Amiga port"
in comments, and every behaviour change can be switched off with a define (below).


The patches
-----------
Core, no change to what is emulated:

 0001  Build the core on big-endian hosts (m68k)
       cpcdefs.h defined CPC_LSB_FIRST unconditionally; it is now left to the build
       system (src/Makefile already passes -DCPC_LSB_FIRST).
 0002  render: optional hook telling the host which lines changed
       Render_LineChangedHook; NULL (the default) keeps the old behaviour.
 0003  Speed-ups A-D for slow hosts (pixel-exact)           NO_A, NO_B, NO_C, NO_D
       skip cells outside the visible area; cached pixel longs per cell; per-column
       sprite mask; inline paletted cell path.
 0004  Speed-up E: run-based CRTC stepping, inline Z80 data memory access      NO_E
 0005  Speed-up F: HALT fast-forward (a halted Z80's cycles batched to the
       next CRTC event)                                                         NO_F

Fixes:

 0006  Fix the 16-bit audio output conversion
       AudioEvent_ConvertToOutputFormat_16BitStereo/Mono read the event buffer as
       16-bit words, but it holds 4 bytes a sample. Two samples were consumed per
       output sample: half of each block played at half speed, the rest was silence.
 0007  Frame skip: decide one frame ahead so drawn frames start cleanly
       Drawing was turned back on at the frame boundary, mid-line, so one row of every
       drawn frame was misplaced (FrameSkip has the same flaw). CPC_SkipNextFrameHook
       lets a host skip frames; NULL keeps the old behaviour.
 0008  Plus: horizontal soft scroll in modes 0 and 1                 NO_HSCROLL_FIX
       The paletted renderer shifted the graphics bytes as plain bits, right only in
       mode 2; in modes 0 and 1 it mixed neighbouring pixels' bits (Sonic GX scrambled
       throughout, Ghosts'n Goblins GX at times). Now a per-pixel shift, as the
       true-colour renderer already does.
 0009  Plus: raise the programmable raster interrupt at HSYNC start      NO_PRI_FIX
       It was compared at HSYNC end, ~R3 characters late, and Sonic GX's chain of PRI
       interrupts missed lines (split screens and palette changes stopped). Also raised
       at once when PRI is written with the current line during HSYNC. CPCEC's timing.

 0011  Disk images: fix the DSK and EDSK loaders                         NO_DSK_FIX
       EDSK: sectors were stepped and copied by the larger of their stored length and
       their ID's size. A short sector, like the common N=6 protection holding 6144
       bytes, read past the image buffer and corrupted the rest of the track. Tracks
       with more than 29 sectors now use a 512-byte header. Standard DSK: every sector
       now occupies the track header's size, as in CPCEC. Also fixed: an off-by-one,
       pointers left dangling after a format, and a debug printf in FDC_BeginSeek.

 0012  Paletted renderer: draw the border in the border pen's colour     NO_BORDER_FIX
       The paletted border took its colour from ConvertedColourTable[16], which only
       the true-colour renderer fills, so it kept the colour palette index 0 first
       held (BASIC's blue) for the whole session.
 0013  Z80: overflow flag on SUB, SBC, CP and SBC HL                      NO_Z80V_FIX
       V for A - r was computed as (r^A)&(r^result), the exact opposite of the correct
       (A^r)&(A^result) whenever the operands' signs differ. Old games rarely test V
       after a subtraction, but compiled code does for every signed compare (SDCC:
       sub/sbc; jp po; xor 80h; jp m). Puzzle Bobble froze at the start of round 1.
 0014  Paletted renderer: free the palette when it is nearly full        NO_PALGC_FIX
       Each new colour took one of 256 host palette entries for good (the Palette_Reset
       in Render_DumpDisplay is commented out). Plus games use many colours, so after a
       game or two the palette filled and new colours were drawn in stale entries'
       colours. At 224 entries it is now freed at a frame's end; RGB output unchanged.
 0015  CPC_PowerCycleMemory: clears main, expansion and ASIC RAM, for a host's Power ON
       (a reset alone left the previous game's memory behind). Not called by the core.
 0016  Paletted renderer: keep palette entry 0 black                      NO_BLACK0_FIX
       Blanking is drawn with entry 0, which went to whichever colour was stored first;
       after the palette was freed a game's first colour filled every blank area.
 0017  Plus: IM2 vector worked out at interrupt acknowledge                NO_IVEC_FIX
       A Gate Array 52-line interrupt (PRI 0) reused the last DMA vector and ran the
       DMA handler; a DCSR write also cancelled a pending raster interrupt. Sonic GX's
       title and demo levels (one DMA interrupt per row re-aiming the split) were
       scrambled. Now matches CPCEC; no other homebrew cart changes.
 0018  Z80: NO_Z80V_FIX builds again
 0019  Plus: hold the interrupt request while ASIC interrupts are pending, and
       raise DMA channel INTs in channel order                NO_INTHOLD_FIX, NO_DMA_STAGGER
       A pending DMA 0 interrupt was taken a line late after DMA 1's, and all channels
       ran at once. Sonic GX's split screen slipped in Green Hill and its special stage
       froze. Now matches CPCEC; no other homebrew cart changes.

More speed for slow hosts (pixel-exact; RGB output identical on every test cart):

 0020  Paletted renderer: keep the palette below 64 entries              NO_PALGC_LOW
       The palette is compacted at a frame's end as soon as an entry of 64 or above
       is in use, keeping each pen's exact colour, so a Plus game fits in 5 or 6
       Amiga bitplanes instead of 8. Palette numbering changes only.
 0021  Plus: table-driven horizontal soft scroll                       NO_SCROLL_TABLE
       The per-pixel shift is a fixed bit permutation: now four byte lookups.
 0022  CRTC: defer quiet cycles and draw them in one run                    NO_DEFER
       Cycles short of the next CRTC event are counted and drawn later in one run,
       before anything that could change what they draw. Sonic GX's core time on a
       68040 fell from 14.9 to 12.9 ms a frame (with 0021).
 0023  Plus: skip transparent sprite rows                                  NO_SPRROW
 0024  Plus: merge only the sprite pixels a lores host reads   NO_SPREVEN, NO_SPRCOL
       At PIXEL_STEP 2 only the 8 even pixels of a column are merged, and only the
       sprites that cover the column are visited (about 3 instead of 16 tests).
       SPR_PAD pads the code (Emu68 timing moves with the code layout); NO_SPRPAD.

Timing and sound (behaviour changes, checked against CPCEC and a reference AY):

 0025  CRTC: register writes at their I/O cycle, not at the start of the OUT
                                                             NO_IOTIME_FIX, IOTIME_ALL
       An OUT reached the CRTC at the start of its instruction, 2-4 us early. Pinball
       Dreams' R0 write then missed the end of a line and the frame lost sync (rolling
       picture, crash at ball launch). Now plays like CPCEC.
 0026  Sound: AY rendering closer to the chip      NO_SNDAA, NO_SNDENV_FIX, NO_SNDLEVELS,
                                          NO_SNDNOISE_FIX, NO_SNDUNIPOLAR, NO_SNDLUT_FIX
       Averaged over each output sample (no aliasing), envelope rate and hold shapes,
       noise rate, 0..124 levels, unipolar output, the 16-bit lookup (crackle).
 0027  Plus: ASIC register writes at their write cycle, DMA at HSYNC start
                                                 NO_ASICTIME, NO_ASICTIME_SPR, NO_DMAPHASE
       Sonic GX's interrupt code ran about 10 characters late against the beam.

More speed, for the Emu68 JIT on a PiStorm (pixel-exact):

 0028  Speed-ups for the Emu68 JIT; I/O lead carried over
                         NO_EMUBR, NO_SPRINL, NO_SPRLINE, NO_HINTS, NO_Z80TAIL,
                         NO_IOAHEAD_DEBT
       Hot loops shaped for Emu68's static branch guess, sprite pixels composed once a
       line. With a recorded profile (gcc -fprofile-use) Sonic GX's whole-run core
       time on an A1200 PiStorm fell from 12.5 to 8.7 ms a frame.

Disk drives:

 0029  An 80-track image gets an 80-track drive                         NO_DSK80
       Drive A was a 43-track 3" drive, so 3.5" images stopped at track 42 (Pinball
       Dreams' Beat Box and Nightmare tables never loaded).
 0030  Disk images: write changes back to the .dsk file
       Only changed sectors are patched into the original file (standard stays
       standard where it can); the original is kept once as <name>.dsk.bak. Used
       only when a host calls DskWrite_Flush.

Monitor and tape:

 0031  Monitor: 62-character line threshold and a horizontal flywheel
                                                   NO_MONLINE_FIX, NO_HFLYWHEEL
       Pinball Dreams' 21st Century logo (66/62-character lines) was half height
       (106 lines, CPCEC 226); per-line hsync changes no longer shift alternate lines.
 0032  Tape: pause timing at 4 MHz; accessors for a host            NO_TAPE_FIX
       TZX pauses were converted at the Spectrum's 3.5 MHz, 12.5% short.

1.1 (code review fixes and the tape sound):

 0033  Disk write-back: read a track's sector IDs only inside its block
       An extended track claiming 30-61 sectors in a 256-byte block made the
       write-back read past the block (past the file for the last track).
 0034  Disk write-back: refuse when the temp or backup name would clash
       On a volume that cuts names to 30 characters, <name>.tmp/.bak/.old could
       be one file or the image itself. New host hooks Host_SameFile and
       Host_NameKept; the write-back is refused before anything is touched.
 0035  Tape: the loading sound, for a host to mix in
       The tape level (1/8 of full scale, as CPCEC) mixed into the host's sound
       block while a host sets TapeAudio_On; off, nothing changes.

1.2 (the hires changed-line fix):

 0036  render: the changed-line hook names the surface row in scanline mode
       In scanline mode (a host's hires picture) CPC line i goes to surface row
       2i, but the hook named row i, so a host converting only changed rows kept
       stale lines on screen. Normal (lores) output is unchanged.

1.4 (speed-ups and save states):

 0037  Speed-ups: no sprite line mask on undrawn lines; I/O lead tested first
       While a frame is not drawn (frame skip) the Plus sprites active on a
       line are worked out only when drawing comes back on.              NO_SKIPSPR
       The I/O lead is tested before it is taken.                    NO_IOTAKE_TEST
       Pixel-exact.
 0038  Save states: save and load the whole machine exactly            NO_SAVESTATE
       SNA v3 (RAM and registers for other emulators) plus a versioned,
       CRC-checked block with every core file's state and the inserted disks;
       big-endian and fixed width, so states move between PC and Amiga. A load
       is checked first and applied whole, or the running machine is put back.
       A resumed run gives the same frames and sound as an uninterrupted one.

1.5 (black pens):

 0039  Paletted renderer: black pens get an entry of their own   NO_BLACK0_FIX
       Entry 0 is never matched to a pen. A host that shows entry 0 as its
       screen surround in the border colour (Amiga colour 0) drew black pens
       matched to it in the border colour: black pixels vanished on a
       non-black border (R-Type's Easter Egg logo). Palette numbering only:
       RGB output identical.

1.7 (black pens share entry 0 again):

 0040  Paletted renderer: black pens share entry 0 while the border is black
                                                               NO_BLACK0_SHARE
       Keeping black pens off entry 0 cost an entry: a game using 32 colours
       needed index 32, and on an Amiga a sixth bitplane for many lines. While
       the border is black, black pens may use entry 0 again; when it turns
       another colour they move to a black entry of their own at once, and the
       host is told to show entry 0 black for the rest of that frame. Palette
       numbering only: RGB output identical.

1.8 (less controller lag, Z80 timing):

 0041  Frame end at the CPC's VSYNC; sound kept on the fixed grid     NO_VSYNCCUT
       Each frame ended a fixed 19968 cycles after the last, wherever that fell in
       the CPC's own frame, so a game that reads the joystick before the cut and
       draws the answer below it showed it a frame late. Frames now end 32 cycles
       after the monitor's VSYNC (followed as a game moves it); the CPU, the sound
       and the machine at each point of the old fixed grid are unchanged, for a
       host that sets CPC_AudioFrameHook. Without the hook: the old fixed frames.
 0042  Save states: the VSYNC-cut values in a chunk of their own (ARNX)
       The two values 0041 adds to a state go in a new chunk that older builds
       skip, so a state from this build loads in 1.7 and 1.7.1.
 0043  Z80: NOP counts of LD (HL),n, CPI/CPD and the repeating block
       instructions                                                NO_Z80TIME_FIX
       An audit of every opcode (1876 tests) against CPCEC found 15 counts that
       differed: LD (HL),n 3 (was 2); CPI/CPD 4 (was 5); CPIR/CPDR 6 a repeat, 4
       the last pass; INIR/INDR/OTIR/OTDR 6 a repeat, 5 the last (were swapped).
       All 1876 now match, and every I/O position already did.
 0044  Joystick: a host hook at the game's read of the joystick row  NO_JOYREREAD
       CPC_JoyReadHook (NULL by default) is called before a read of keyboard row
       9, so a host can read its stick again at the game's own read.

1.9 (I/O timing):

 0046  Plus: writing a new raster interrupt line cancels one already
       waiting                                                       NO_PRI_CLEAR
       A PRI write with a new non-zero line clears a raster interrupt that is
       pending and not yet taken, as CPCEC does (its source names Eerie Forest).
 0047  I/O timing: PPI accesses at their own I/O cycle             NO_PPI_IOTIME
       Only CRTC writes were timed at the OUT's cycle. Reads and writes of the PPI
       (the VSYNC bit, keyboard and joystick, tape, the sound chip) now are too: a
       game polling the VSYNC bit saw it 4 NOPs late before.

2.6.1 (patches 57-58 only):

The RTG framework (0057) times the display's refresh by single page flips when the graphics
driver waits for a refresh on every ScrollVPort, as Emu68's VideoCore.card 2.0 does. The old
way, a pan there and back, took two refreshes with it and was turned down. Other drivers are
timed as before. 0058 has the version strings. Patches 1-56 and 59 are 2.6's.

2.6:

 0053  Z80: carry, sign and half carry flags; the return address in interrupt mode 0
                                                             NO_Z80FLAGS, NO_IM0RET
       IN r,(C) keeps the carry, BIT 7 of a byte in memory sets the sign, and 16-bit ADD,
       ADC and SBC and CPI and CPD give the half carry. An interrupt in mode 0 returns to
       the next instruction.
 0054  Plus: the run-based CRTC draws exactly what the per-cycle one does; DMA pauses
              NO_INRUN, NO_SPRFLUSH, NO_HALFSKIP, NO_KEEPMASK, NO_DCSRLONG, NO_DMAPAUSE,
              NO_DMACH3
       An IN that writes to the CRTC or the Gate Array ends the quiet run, and cells before
       a sprite pixel write are drawn before it. Three savings that change nothing drawn.
       Sound DMA: PAUSE 0 is no pause, PAUSE 1 lasts one step of the prescaler.
 0055  Tape: steps that end nothing are played in one go               NO_TAPEBATCH
 0056  Disks: drives 2 and 3, a track with fewer sectors; the last byte of a snapshot
                                            NO_DRIVE23, NO_IDWRAP, NO_SNAPEND

The new host code is in 0058 (0054 in 2.5): save states are named after the game file's
CRC-32 as well as its name (NO_STATEID); a state loaded from the menu leaves the menu open
(NO_LOADSTAY); the second read of a CD32 pad in a frame takes one CIA read (NO_PADQUICK);
and small fixes to the menu keys, pad 2 and the sound set-up (NO_HOST26). The numbers
0053-0055 in the 2.5 and older notes below are 0057-0059 now.

2.5 (fixes from a review of the whole code):

 0049  Tape: Direct Recording blocks, damaged and unusual files      NO_TAPESAFE
       Block 0x15 had an empty handler. Zero-length pulses divided by zero, pulses over
       57344 T-states overflowed, a loop past 255 blocks never ended, jumps back were
       read as unsigned, and blocks past the end of the file were read.
 0050  Sound: keep events at the end of a sample; bound the Digiblaster buffer
                                          NO_EVKEEP, NO_DIGIBOUND, NO_STATESAMPLES
       A sound event left over at a sample's end could block or lose those after it
       (1767 in 3000 frames of Ghosts'n Goblins GX). Sound switched on after playing
       without it wrote past the end of the sample buffer.
 0051  Disks: DskWrite_SameDisk, is this file the disk in the drive?
       For the host: a save state names its disks' files, and many games have a Disk1.dsk.
 0052  Power ON: nothing left of the last game; cartridges with missing blocks
                                                       NO_COLDCHIPS, NO_CARTGAPS
       The renderer's soft scroll, the ASIC palette, CRTC, Gate Array, DMA and Z80 I/R
       kept values from the game before. A cartridge with 1, 3 or scattered blocks left
       NULL pages.

The new host code is in 0054 (0050 in 2.4): an exact save state given at start loads once the
screen is open (NO_STARTSTATE); a state's disk goes to its file only when that file is the
same disk (NO_SAMEDISK); a disk that couldn't be written is tried again each time
(NO_WBRETRY); settings files are written to a temporary file first (NO_SAFEFILES); and
libnix's own Ctrl-C exit is off (NO_CHKABORT). The numbers 0049-0051 in the 2.4 and older
notes below are 0053-0055 now.

2.4 (Amiga host only): the core patches are 2.3's. 0049 (rtgfw) has one fix, ported from
AmiC64's copy of rtgfw: with the anchor pan below the caller's priority (RTG + AHI, or no
sound), a caller late every frame never let the pan run, and the picture froze while the
game and its sound carried on. vt_present now raises a pan still below the caller 25 ms
later, and an anchor whose pan was raised that way is left out of the phase (its reading
is the caller's present, not the blank). 0050 changes only the version strings.

2.3 (Amiga host only): the core patches are 2.2's. 0050 holds the new host code:
Auto-start disks, typing the core's AMSDOS autorun command after Power ON (NO_AUTODISK);
file requesters by type (NO_TYPEFILTER) with ASL's Pattern gadget (NO_PATTERNGAD) and
their own first drawers, CARTDIR= DISKDIR= TAPEDIR= (NO_MEDIADIRS); the menu's Joy port and
Mouse port names (NO_PORTNAMES); the Sound menu (Sound Output Paula or AHI in any AHI
mode, AHI Mode; SOUNDMENU, which the Makefile now sets, and NO_SOUNDMENU leaves it out);
the big RTG menu across the whole width of a widescreen mode with file extensions
(NO_WIDEMENU, NO_WIDELABEL, NO_WIDEEXT); its font used again when an earlier run left it
loaded (NO_FONTLEFT); Pad 2 as a CD32 pad read only while one answers in port 1
(NO_PAD2ID); and Space only Space with the joy keys off (NO_SPACEFIRE). 0051 (headless)
can auto-start a disk the same way (AUTODISK=1 with DISKA=; NO_AUTODISK).

2.2 (Amiga host only): the core patches are 2.1.1's. 0049 (rtgfw) adds the RTG screen mode
choice (src/rtg_mode.c from rtg-framework master 989a39d, on the 2.1 copy). 0050 holds the
new host code: the big RTG menu at 1920x1080 / 1280x720 (NO_BIGMENU), the RTG play mode
choice (NO_RTGMODE, also leaves the rtgfw part out), Pad 2 on Amiga port 1 as CPC joystick 2
(NO_PAD2) and file names in the menu's media fields (NO_MEDIANAME).

2.1.1 (Amiga host only): the series is 2.1's but for 0050, the host: USB pads
(lowlevel.library ports 2-3) become an option, off by default (NO_USBPADS), and a pad on
"KTRL CD32+" is read once a frame (NO_KTRLONCE).

2.1 (Amiga host only): the core patches are 2.0's, and the series has the same 51
patches. 0049 (rtgfw, vendored from rtg-framework f5678a3) adds diagnostics for boards
without vblank timing (NO_RTGDIAG). 0050 holds the new host code: the RTG screen reopens
as one page with plain writes when a board's vblank timing can't be measured
(NO_VBLFALLBACK), RTGVBL=0 reaches Arnold-060 (NO_RTGVBL060), a longer CD32 latch wait
(NO_CD32LATCH200) and a message when there is no AGA or RTG screen (NO_NEEDAGA).

2.0 (Amiga host only): the core patches are 1.9's, and the series has the same 51
patches. 0050 holds the new host code: CD32 pads read the way FAmiga reads them, a
"KTRL CD32+" pad type (NO_CD32KIT), and the launcher words, ENV:AmiEmu/Display and
return codes, with Arnold starting Arnold-060 by itself on a 68060 (NO_LUPA).

Tools:

 0010  Diagnostics for hardware tracing (TRACE_HW, PAL_COUNT; off by default)
 0045  Diagnostics: Z80 opcode-timing trace (Z80TRACE, off by default; with
       LAGTRACE in 0044, where the game reads the joystick row)
 0048  Diagnostics: interrupt check before each instruction (IOT_INT_SAMPLE, off
       by default; a test switch, it moves the HALT exit by one NOP)
 0049  RTG display framework for the AmigaOS host (src/amiga/rtgfw): rtgfw,
       Copyright (c) 2026 z00p, under the MIT licence (its LICENSE file), not
       the GPL; a separate work vendored from its repository (SOURCE.txt names the
       commits and the few local differences). Only the Amiga host uses it.
 0050  AmigaOS host: Arnold for Amiga (src/amiga, built with bebbo's amiga-gcc)
 0051  Headless test host (src/headless: frame checksums, PPM, key scripts, WAV,
       disk insert / write-back / sector dumps)


How it was tested
-----------------
- Headless (x86 Linux, gcc): every step of the series builds. Frame checksums of the
  Plus system cartridge and four GX4000 homebrew titles after 600 frames are identical
  to unmodified upstream through patches 1-7. Patch 8 changes only Sonic GX, which is
  then correct; patch 12 changes only the border colour. During development, the full checks covered 150 checkpoints on 50
  cartridges, including gameplay driven by key scripts.
- Disks: generated test disks in standard and extended DSK formats. They cover DATA,
  SYSTEM and CP/M boot formats, odd sector sizes, gaps, weak and deleted sectors, an
  unformatted track, 42 tracks and two sides. A Z80 probe on the disk checks the FDC
  directly. Also tested: SAVE and FORMAT with the written-back image checked, and
  13 real disks compared with CPCEC. Clean under AddressSanitizer.
- Z80 timing (patch 43): an opcode-timing audit (seven test cartridges, 1876 tests)
  matches CPCEC on every NOP count and I/O position. A sweep of 80 cartridges over 1500
  frames showed each in a sound state.
- I/O timing (patches 46-47): an I/O test cartridge run in Arnold and CPCEC; its
  VSYNC probes now match exactly. Over 1500 frames, patch 46 changes 9 of 81 cartridges
  (all in their sound) and patch 47 moves the timing of 62; both checked in play on
  an A1200. With NO_PRI_CLEAR and NO_PPI_IOTIME the build matches 1.8 on all 81.
- 2.6.1: on an A1200 (PiStorm32, Emu68 26.0, VideoCore.card 2.0, Sonic GX) the refresh is found
  at 16.64-16.67 ms; 2.6 measured 33.3 ms there and wrote its frames at once. Paula, 4832 frames,
  and AHI, 5804 frames: none late or skipped; one sound gap on Paula, none on AHI. In WinUAE the
  pictures are 2.6's, and without that driver the timing goes the old way.
- 2.6: with every define above on, the program is 2.5's byte for byte but the version
  strings. 26 cartridges over 2500 frames draw the same pictures as a build with NO_E
  (per-cycle CRTC); in 2.5 four of them had wrong frames. 57 regression runs give 2.5's
  pictures and sound. Four real tapes load to the same pictures. On an A1200 (PiStorm32,
  RTG, Paula) the work for a frame falls from 8.76 to 8.31 ms in Sonic GX and from 6.24
  to 6.06 ms in Puzzle Bobble.
- 2.5: with NO_STARTSTATE, NO_STATESAMPLES, NO_DIGIBOUND, NO_COLDCHIPS, NO_CARTGAPS,
  NO_EVKEEP, NO_TAPESAFE, NO_SAMEDISK, NO_SAFEFILES, NO_WBRETRY and NO_CHKABORT the
  program is 2.4's byte for byte but the version strings. Fixes on, 19 cartridges over
  700, 1500 and 3000 frames draw the same pictures as 2.4; the sound differs in the six
  that lost sound events. Four real tapes load to the same RAM, and one turned into a
  single Direct Recording block loads its game. Damaged tapes and cartridges are clean
  under AddressSanitizer.
- 2.4 (patches 49-50 only): the fix has no switch. The release programs rebuild byte for
  byte from this source with their own build date and time. Patches 1-48 and 51 are
  2.3's. On an A1200 (PiStorm32, 1080p, Sonic GX, 90 s runs) 2.3 and 2.4 give the same
  frame rate on RTG + AHI, RTG + Paula and AGA; with a program hogging the CPU, 2.3
  showed 38 of 4501 frames and 2.4 showed 4473.
- 2.3 (patches 50-51 only): with NO_AUTODISK, NO_TYPEFILTER, NO_MEDIADIRS, NO_PORTNAMES,
  NO_SOUNDMENU, NO_WIDEMENU, NO_WIDELABEL, NO_WIDEEXT, NO_FONTLEFT, NO_PAD2ID and
  NO_SPACEFIRE the object code is 2.2's but the version strings. Patches 1-49 are 2.2's.
- 2.2 (patches 49-50 only): with NO_BIGMENU, NO_RTGMODE, NO_PAD2 and NO_MEDIANAME the
  object code is 2.1.1's but the version strings. Patches 1-48 and 51 are 2.1.1's.
- 2.1.1 (patch 50 only): with NO_USBPADS and NO_KTRLONCE the object code is 2.1's but
  the version strings. Patches 1-49 and 51 are 2.1's.
- 2.1 (patches 49-50 only): with NO_RTGDIAG, NO_VBLFALLBACK, NO_RTGVBL060, NO_CD32LATCH200
  and NO_NEEDAGA the object code is 2.0's but the version strings. Patches 1-48 are 2.0's;
  steps 48-51 build headless with the same checksums as 2.0's.
- 2.0 (patch 50 only): with NO_LUPA and NO_CD32KIT the host's object code is 1.9's.
  Patches 1-49 are 1.9's; steps 48-51 build headless with the same checksums as 1.9's.
- Frame end at VSYNC (patch 41): with the host hook, the same sound, registers and RAM
  at every point of the old frame grid; save states resume exactly, and states move
  between this build and 1.7 both ways (patch 42).
- Puzzle Bobble (patch 13) now matches CPCEC frame for frame into play. Seven other
  homebrew carts change slightly in timing with it; all were checked against CPCEC.
  Patch 14 changes only palette numbering: RGB output identical on every affected cart.
- Frame skip: frames drawn with skipping on are identical to the same frames with
  every frame drawn.
- Sonic GX and Ghosts'n Goblins GX were compared frame by frame with CPCEC (cngsoft).
  Caprice32 and MAME show the same Sonic GX corruption the old code had.
- Amiga: WinUAE regression runs, and real hardware. An A1200 with a PiStorm32 (Emu68)
  runs at full speed using 39-58% of the frame budget with sound. Sonic GX runs at 50 fps
  without frame skip (about 60% of the frame time). BigMig (MiSTer) was tested up to
  1.9; it is no longer supported from 2.0.


Amiga build
-----------
See amiga/Arnold/README.txt. In short: CPC 6128 Plus / GX4000 cartridges (.cpr), disks
(.dsk, with the system cartridge's BASIC and AMSDOS) and snapshots (.sna). It needs a
68040 or better (PiStorm/Emu68 or a 68040/68060 card) and AGA or an RTG card, with sound
through Paula or AHI. Help opens the menu. 2.6.1 times RTG
frames to the refresh with VideoCore.card 2.0 as well. New in 2.6: games whose
files have the same name keep separate save states, a state loaded from the menu leaves the
menu open, and each frame takes a little less work. 2.3 brought: Auto-start disks
(Power ON with a disk in drive A types RUN" or |CPM); file requesters that list only their own kind of
file, with a Pattern field, opening first in the carts, disks and tapes drawers; Joy
port and Mouse port in the menu; a Sound menu (Paula or AHI in any AHI mode, on the AGA
and RTG screens; the HDMI sound item is now Sound Output AHI); Hires screen, Frame skip
and Refresh in the Display menu, and no RTG screen switch in the menu (the icon chooses
the screen); the big RTG menu fills the whole width and shows file extensions; Mouse
port as a CD32 pad reads port 1 only while one answers there; with the joy keys off,
Space is just Space. 2.2 brought: on a 1080p or 720p RTG output the menu opens big and
sharp (1920x1080 or 1280x720, whole-number scaling); the RTG screen mode for play can be
picked (RTGMODE=, Display > RTG mode); a joystick or pad in port 1 is the CPC's second
joystick, for two players; the menu's media fields show file names. 2.1.1 brought: USB
pads are an option, off by default (on some setups lowlevel.library read the pad in port
2 a second time); "KTRL CD32+" reads the pad once a frame. 2.1 brought: when a board's
vblank timing can't be measured, the RTG screen reopens as one page instead of staying
blank; RTGVBL=0 reaches Arnold-060; a longer CD32 latch wait; PadTest.dsk shows joystick
0 as games read it; without AGA or RTG, a message says what Arnold needs. 2.0 brought:
the program Arnold with two presets as white cartridges, AGA and RTG; on a 68060 card
Arnold starts Arnold-060 by itself; CD32 pads read the way FAmiga reads them
(Afrotechmods) and a "KTRL CD32+" pad type; launcher words (AGA, RTG, ONEGAME, PROFILE=,
PREFS=), ENV:AmiEmu/Display and return codes, as in AmiPCEngine, AmiGameBoy and AmiMSX;
BigMig (MiSTer) is no longer supported. 1.9 brought: on the RTG screen with HDMI sound,
a missed timing check in the frame lock no longer holds up the emulation for a whole
frame (the occasional small hitch some sessions had every few seconds), and the I/O
timing patches (0046, 0047). 1.8 brought: less delay from joystick to picture (on a
PiStorm A1200 about 7 ms less on the RTG screen with HDMI sound, about 5 ms on AGA): the
frame ends at the CPC's VSYNC (patch 0041), the stick is read again at the game's read
(0044, JOYREREAD=) and on the RTG screen each frame starts as late as it safely can
(LSMARGIN=); the RTG frame lock flips between two pages; the Z80 timing fix (0043); 1.8
states load in 1.7 (0042). 1.7.1 read the CD32 pad's buttons again (host code only). 1.7
brought: on the RTG screen with HDMI sound (or no sound) each frame is timed to the
display's refresh (RTGLOCK=), so none is dropped or shown twice, and an occasional black
frame is gone; on the AGA screen heavy frames get 4 ms more time (LEAD=) and black pens
share entry 0 again (patch 0040); Sound tone (Bright, Soft or Warm, Soft by default) for
Paula and HDMI sound. 1.6 brought HDMI sound on the RTG screen of a PiStorm with a Pi 4
or CM4 (16-bit stereo through AHI and the separately installed emu68hdmi.audio driver).
1.5 brought fast-forward (hold ` , the key left of 1), auto-start tapes (the load
command typed after Power ON), black pens off palette entry 0 (Amiga colour 0 shows the
border colour) and on-screen messages that show on RTG screens with scanlines. 1.4
brought exact save states (four slots per game, Left/Right Amiga + F1-F4), tear-free RTG
writes timed to the vertical blank, the BigMig preset on the RTG screen and a small
speed gain. 1.3 brought a smoother AGA display (only the bitplanes in use are shown, and
the log is no longer written to disk every second). 1.2 added an optional RTG screen
(experimental, with scanlines and the Arnold RTG preset) and Games.db, settings for
known games by image CRC-32.

Builds: Arnold (68040; the one for PiStorm/Emu68) and Arnold-060 (68060 cards). Both
are soft-float, with no FPU needed. 1.6's -O3 and 68030 builds are gone.

Built with: bebbo's amiga-gcc (codeberg.org/bebbo/amiga-gcc), -noixemul;
  cd src/amiga && make TARGET=Arnold CPU=68040 OPT=-O2
