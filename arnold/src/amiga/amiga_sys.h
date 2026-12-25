/* Arnold on AmigaOS: the OS-facing half of the host. No Arnold headers here
 * (cpcglob.h has its own BOOL, which clashes with exec/types.h), so
 * host_amiga.c talks to the Amiga through this small interface only. */
#ifndef AMIGA_SYS_H
#define AMIGA_SYS_H
/* Pad 2 (30 Nov 2026): the second CPC joystick from Amiga port 1 needs the CD32 kit's read */
#if defined(NO_CD32KIT) && !defined(NO_PAD2)
#define NO_PAD2
#endif

/* Display: an 8-plane PAL screen, lores (cw = 384) or hires (cw = 768),
 * double-buffered. The chunky buffer the core renders into is cw x ch; the
 * screen may be smaller (overscan limits) and shows the centred part of it. */
int  Sys_OpenDisplay(int cw, int ch, int hires);
void Sys_CloseDisplay(void);
void Sys_SetPaletteEntry(int index, unsigned char r, unsigned char g, unsigned char b);
void Sys_ShowFrame(const unsigned char *chunky, int pitch);  /* c2p changed lines, flip */
void Sys_MarkLineDirty(int y);  /* chunky line y changed: convert it into every buffer */
long Sys_WaitFrame(void);                                    /* frame pacing; returns us behind schedule */
void Sys_SetPacing(int timer, unsigned long frame_us);       /* 0: one frame a VBlank; 1: E-clock timer, frame_us apart */
/* Video mode of both screens: 0 Auto (default monitor, as Workbench), 1 PAL, 2 NTSC */
extern int Sys_VideoMode;
unsigned long Sys_ModeID(unsigned long key);                 /* LORES_KEY / HIRES_KEY with the chosen monitor */
extern unsigned long Sys_DisplayFrameUs;                     /* measured VBlank interval of the last emulation screen */
int  Sys_Display50Hz(void);

/* Input. Sys_Poll drains Intuition events; returns 1 if the user asked to quit. */
int  Sys_Poll(void);
void Sys_RequestQuit(void);
int  Sys_GetKey(int *rawcode, int *down, int *qualifier);  /* 1 while key events are queued */
#define SYS_JOY_UP    0x01
#define SYS_JOY_DOWN  0x02
#define SYS_JOY_LEFT  0x04
#define SYS_JOY_RIGHT 0x08
#define SYS_JOY_FIRE1 0x10
#define SYS_JOY_FIRE2 0x20
unsigned Sys_ReadJoystick(void);   /* port 2 (the joystick port) */
unsigned long Sys_JoyRaw(int port); /* last lowlevel.library ReadJoyPort value (KEYLOG) */

/* Sound: Paula, channels 0 (left) and 1 (right), 8-bit, one block per frame.
 * Sys_AudioOpen allocates the channels through audio.device; period is the
 * Paula period, samples the block length (even). Sys_AudioQueue takes a frame
 * of the core's 16-bit native-order stereo samples; a VBlank interrupt hands
 * the queued blocks to Paula one per frame. */
int  Sys_AudioOpen(int period, int samples, int audint);   /* audint: fed by Paula's own interrupt, not the VBlank */
unsigned long Sys_ChipClock(void);   /* Paula clock, Hz (PAL 3546895, NTSC 3579545) */
void Sys_AudioClose(void);
extern int Sys_AudioAhi;             /* before Sys_AudioOpen: HDMI sound through AHI wanted */
int  Sys_AudioAhiOn(void);           /* 1: this open went to AHI, 0: Paula */
extern int Sys_AudioTone;            /* hdmifilt: the sound's low-pass, Paula and HDMI: 0 bright (off), 1 soft, 2 warm (A1200 filter) */
void Sys_AudioLock(unsigned long frame_us);   /* sonic16: frames timed to the HDMI refresh, frame_us each (0: not) */
void Sys_AudioQueue(const unsigned char *s16stereo, int samples);

void Sys_AudioPause(void);           /* DMA off; the next Sys_AudioQueue restarts it */
#ifdef SOUNDMENU
/* The Sound menu (13 Dec 2026, switch SOUNDMENU; amiga_audio.c): Sound Output Paula or AHI in any AHI
 * mode, on both screens. Sys_AudioAhi asks for AHI before Sys_AudioOpen, in Sys_AudioAhiMode. */
#define SYS_AHI_HDMI 0x001f0012UL            /* emu68hdmi.audio 16 bit low latency: the old HDMI sound item and HDMISOUND */
#define SYS_AHI_AGA_TEXT "Sound: AHI (AGA: heard only with the AGA picture on the PiStorm HDMI)"
extern unsigned long Sys_AudioAhiMode;       /* the AHI audio mode ID; 0 = AHI_DEFAULT_ID (Automatic: AHI Prefs' mode) */
enum { SYS_SND_OK, SYS_SND_NODEV, SYS_SND_MODE, SYS_SND_STOPPED, SYS_SND_SLOW };
extern int  Sys_AudioWhy;                    /* why Paula plays although AHI was asked for (SYS_SND_*) */
extern char Sys_AudioAhiName[48];            /* the mode AHI plays in, after an open that went to AHI */
int  Sys_AhiAllowed(void);                   /* AHI can run here: a 68040 or 68060 */
int  Sys_AhiModeName(unsigned long id, char *buf, int len);   /* 1 the mode exists (its name in buf), 0 gone, -1 no ahi.device */
int  Sys_AhiModePick(void *win, void *screen, unsigned long *id);   /* AHI's mode requester: 1 picked, 0 cancelled, -1 no ahi.device */
int  Sys_AhiIsHdmi(unsigned long id);   /* 1: the mode (0 = AHI Prefs' default) is the Emu68 HDMI driver's */
int  Sys_ParseAhiMode(const char *v, int *out, unsigned long *id);  /* AHIMODE=OFF|AUTO|$id|0xid: 1 if valid (out 0 Paula, 1 AHI) */
#endif

/* The menu screen (amiga_menu.c). Sys_Menu edits m and returns an action. */
#define SYS_PATH 256
struct SysMenu {
	char cart[SYS_PATH], diska[SYS_PATH], diskb[SYS_PATH];
	int sound, hires;
	int wide;                /* full-width screen: up to all 384 CPC columns (lores overscan), for games drawn to the left/right border */
	int tall;                /* full-height screen: all 272 CPC lines (PAL overscan), for games drawn into the top/bottom border */
	int skip, refresh;       /* frame skip (max in a row, 0 off) and fixed refresh (1 = every frame) */
	int joykeys;             /* keyboard as joystick: 0 off, 1 cursors, 2 QAOP, 3 cursors + X fire */
	int pad;                 /* port 2 pad: 0 standard 2-button joystick, 1 CD32 pad */
	int speed;               /* game speed: 0 the CPC's 50 Hz (E-clock timer off PAL), 1 follow the display */
	int video;               /* video mode of both screens: 0 Auto (as Workbench), 1 PAL, 2 NTSC */
	int model;               /* SYS_MODEL_*: takes effect on Power ON */
	int running_model;       /* the model of the machine that is running (-1 none) */
	int can_continue;        /* a machine is running (Help brought us here) */
	char prefs[SYS_PATH];    /* shown in the status line */
	int game_prefs;          /* 1: the game has its own <file>.prefs (+game), 2: settings from Games.db (+db) */
	char status[80];         /* one-off status line for the next menu (cleared) */
	char remap[128];         /* the key map (remap= text): the host fills it before the menu, takes it back after */
	int diskwrite;           /* write changed disks back to their .dsk files (22 Oct 2026) */
	char tape[SYS_PATH];     /* tape (.cdt) in the cassette deck (24 Oct 2026) */
	int fasttape;            /* Fast tape: no drawing or 50 Hz wait while the tape plays */
	int tapesound;           /* Tape sound: the tape signal is audible at real speed (25 Oct 2026) */
	int tape_rewind;         /* set by the menu: rewind the tape on Continue / Reset */
	char tapepos[32];        /* "Tape 3/5  " for the status line (host fills it) */
	int rtg;                 /* RTG screen (experimental, 26 Oct 2026): the emulation (and the menu) on an RTG board's 8-bit screen */
	int hdmisound;           /* HDMI sound (Nov 2026): on the RTG screen, sound through AHI and emu68hdmi.audio; a setting of the machine, not per game */
	int hdmifail;            /* host: HDMI sound was asked for but the driver wouldn't open, Paula plays (cleared by a sound change in the menu) */
	int tone;                /* Sound tone (hdmifilt, 4 Nov 2026), Paula and HDMI: 0 bright (as made), 1 soft, 2 warm (Sys_AudioTone) */
	int scan;               /* Scanlines on the RTG screen (SYS_SCAN_*, 1.2) */
	int state_slot;          /* save states (1.4): the slot (1-4) of SYS_MENU_SAVESTATE / SYS_MENU_LOADSTATE */
	char state_label[4][40]; /* the host's labels for the slots ("Slot 1 (empty)"), shown in the Project menu */
	int autotape;            /* Auto-start tapes (1.5): Power ON / Reset types the load command and presses a key at "Press PLAY" */
#ifndef NO_AUTODISK
	int autodisk;            /* Auto-start disks (2.3): Power ON / Reset types the disk's RUN" or |CPM (the core's AMSDOS autorun) */
#endif
#ifndef NO_USBPADS
	int usbpads;             /* USB pads (2.1.1): lowlevel.library ports 2-3 OR'd into the joystick; off by default */
#endif
#ifndef NO_PAD2
	int pad2;                /* Pad 2 (30 Nov 2026), Amiga port 1 = CPC joystick 2: SYS_PAD2_* */
#endif
#ifdef SOUNDMENU
	int ahiout;              /* Sound Output: 0 Paula (default), 1 AHI (greyed below a 68040: Paula plays) */
	unsigned long ahimode;   /* AHI Mode: an AHI audio mode ID, 0 = Automatic (AHI Prefs' default) */
	int ahifail;             /* host: AHI was asked for but Paula played (cleared by a sound change in the menu) */
#endif
};
#define SYS_STATE_SLOTS 4
enum { SYS_MODEL_464 = 0, SYS_MODEL_664, SYS_MODEL_6128, SYS_MODEL_PLUS, SYS_MODEL_GX4000, SYS_MODELS };
enum { SYS_MENU_QUIT = 0, SYS_MENU_POWER, SYS_MENU_CONTINUE, SYS_MENU_RESET, SYS_MENU_SAVE,
       SYS_MENU_SAVEGAME, SYS_MENU_FORGETGAME, SYS_MENU_SHOT, SYS_MENU_SAVESTATE, SYS_MENU_LOADSTATE };
int  Sys_KeyMapEdit(void *screen, void *parent, void *visinfo, char *remap);   /* amiga_keymap.c: the editor window; 1 = OK (remap updated) */
const char *Host_AmigaKeyName(int rawkey, char *buf);   /* host_amiga.c: remap= name of an Amiga rawkey, NULL if none */
int  Sys_Menu(struct SysMenu *m);
void Sys_MenuClose(void);           /* closes the menu screen Sys_Menu leaves open (call after the emulation screen is up) */
void Sys_MenuError(const char *text);
#ifndef NO_NEEDAGA
const char *Sys_DisplayError(void);   /* 2.1: the display didn't open: what Arnold needs on an OCS/ECS Amiga (no AGA), else "Can't open the display" */
#endif
extern void (*Sys_MenuOpenedHook)(void);   /* called once a new menu screen is up (RTG: the host then closes the emulation screen, so nothing else shows between) */
int  Sys_MenuOnRtg(void);           /* the menu screen open now is an RTG screen */
void Sys_ShowPicture(void *screen, const char *name);   /* amiga_iff.c: modal IFF viewer */

/* Workbench start (amiga_wb.c): fills st from the icon's ToolTypes and a
 * project icon; returns 1 when started from Workbench. */
struct SysStart { char prefs[SYS_PATH], media[SYS_PATH], remap[128]; int menu, hires, tall, wide, nosound, skip, refresh, joykeys, pad, speed, video, model, diskwrite, fasttape, tapesound, rtg, scan; char tape[SYS_PATH]; int autotape, hdmisound, rtglock, tone;
#ifndef NO_AUTODISK
	int autodisk;
#endif
#ifndef NO_USBPADS
	int usbpads;
#endif
#ifndef NO_BIGMENU
	int bigmenu;
#endif
#ifndef NO_RTGMODE
	char rtgmode[24];        /* RTGMODE ToolType ("" none) */
#endif
#ifndef NO_PAD2
	int pad2;                /* PAD2 ToolType: SYS_PAD2_*, -1 not given */
#endif
#ifdef SOUNDMENU
	char ahimode[24];        /* AHIMODE ToolType ("" none) */
#endif
#ifndef NO_MEDIADIRS
	char mediadir[3][SYS_PATH];   /* CARTDIR / DISKDIR / TAPEDIR ToolTypes ("" none) */
#endif
};   /* skip -1, refresh 0, others -1: not given */
#ifndef NO_MEDIADIRS
/* 2.3: where each file requester opens the first time (amiga_menu.c): CARTDIR= DISKDIR= TAPEDIR=
 * (ToolType, Shell word, cartdir= diskdir= tapedir= prefs lines); "" = PROGDIR:carts / disks / tapes */
#define SYS_MEDIAKINDS 3
extern char Sys_MediaDir[SYS_MEDIAKINDS][SYS_PATH];
extern const char *const Sys_MediaDirWords[SYS_MEDIAKINDS];   /* "CARTDIR" "DISKDIR" "TAPEDIR" */
void Sys_SetMediaDir(int kind, const char *v);   /* a word's value: PROGDIR: in front of a name without a volume */
#elif !defined(NO_TYPEFILTER)
#define SYS_MEDIAKINDS 3
#endif
int Sys_ParseModel(const char *v);   /* "464" "664" "6128" "PLUS" "GX4000" (any case) -> SYS_MODEL_*, -1 if not one */
int Sys_ParseVideo(const char *v);   /* "AUTO" "PAL" "NTSC" or 0-2 -> 0-2, -1 if not one */
int Sys_ParseSpeed(const char *v);   /* "50" or 0 -> 0, "DISPLAY" or 1 -> 1, -1 if not one */
extern const char *Sys_ModelNames[SYS_MODELS], *Sys_VideoNames[3], *Sys_SpeedNames[2];   /* prefs words */
int  Sys_WBStart(int argc, char **argv, struct SysStart *st);
#ifndef NO_LUPA
/* Lupa launch contract (15 Nov 2026, Lupa's game list spec): the words
 * ROM AGA RTG PROFILE= PREFS= ONEGAME MENU, return codes 0/5/10/20. NO_LUPA: as 1.9. */
extern int  Sys_LupaOneGame;         /* ONEGAME ToolType (Arnold's icon, a preset or the game's own icon) */
extern char Sys_LupaProfile[16];     /* PROFILE ToolType, "" if none */
int  Sys_EnvDisplay(void);           /* ENV:AmiEmu/Display: 0 AGA, 1 RTG, 2 AUTO, -1 not set or not one */
int  Sys_Rerun060(int argc, char **argv);   /* on a 68060: PROGDIR:Arnold-060 with the same words, its rc; -1 not done */
int  Sys_Rerun060WB(const struct SysStart *st);   /* the same from Workbench: the icons' settings as words; closes the log first */
#endif

unsigned long Sys_Millis(void);

/* RTG screen (pilot, 26 Oct 2026; rtgfw, the vendored MIT framework in rtgfw/). Single buffer:
 * one 8-bit CLUT RTG screen written directly under a bitmap lock, only the changed lines, the
 * palette loaded once a frame; no ChangeScreenBuffer, so nothing waits for the RTG refresh.
 * Pacing and sound stay as on AGA. Off: the AGA code runs exactly as before. */
extern int Sys_RtgWanted;            /* the next Sys_OpenDisplay tries the RTG screen first (menu.rtg) */
extern int Sys_RtgActive;            /* the display open now is the RTG screen */
extern int Sys_RtgBlit;              /* RTGBLIT (diagnostic): off-screen bitmap + blit of the changed lines */
extern int Sys_RtgBuffers;           /* RTGBUF=1|3 (diagnostic): 3 = ChangeScreenBuffer triple buffering */
extern int Sys_RtgVblank;            /* RTGVBL (27 Oct 2026): rtgfw RTG_F_VBLANK, the frame written at the display's blank: no tearing */
extern int Sys_PaceLock;             /* sonic16 (3 Nov 2026): RTG frames due just after an HDMI blank (host: with HDMI sound or no sound) */
extern int Sys_RtgDead;              /* RTG failed once: AGA until the user ticks RTG screen again (no retry on every Help) */
extern int Sys_RtgGrabOn;            /* RTGGRAB (tests): every SNAP also reads the RTG screen back (rtg-NNNNN.png) */
extern char Sys_RtgStatus[80];       /* why RTG fell back to AGA, for the next menu's status line ("" none) */
int  Sys_RtgAvailable(void);         /* an RTG board with an 8-bit CLUT mode (asked once) */
unsigned long Sys_RtgMenuMode(int *w, int *h);   /* the 8-bit RTG mode for the menu screen (>= 640x256), 0 if none */
#ifndef NO_BIGMENU
extern int Sys_BigMenu;              /* big RTG menu (amiga_bigmenu.c): 0 classic, 1 big (1080, else 720), 2 720 only, 3 wide, 4 the 4:3 area (not NO_WIDEMENU) */
int  Sys_ParseBigMenu(const char *v);   /* "0" "1" "720" "WIDE" "CLASSIC" "BIG" (any case; "" = on) -> 0-3, -1 if not one */
#ifndef NO_WIDEMENU
extern const char *const Sys_BigMenuWords[5];
#else
extern const char *const Sys_BigMenuWords[4];
#endif   /* prefs / Shell words of 0-3 */
#endif
int  Sys_RtgGrab(const char *name, const unsigned char *chunky, int pitch);   /* RTG mode: show chunky, save the screen as a PNG */
/* Scanlines on the RTG screen (1.2): Off, Hard 25/50/75% (8-bit), Blended light/normal/strong (32-bit) */
enum { SYS_SCAN_OFF = 0, SYS_SCAN_H25, SYS_SCAN_H50, SYS_SCAN_H75, SYS_SCAN_BLIGHT, SYS_SCAN_BLEND, SYS_SCAN_BSTRONG, SYS_SCANS };
extern int Sys_RtgScan;              /* SYS_SCAN_* for the next RTG screen (menu.scan) */
extern int Sys_RtgDepth;             /* RTGDEPTH=8|16|32 (tests): the RTG screen's depth, 0 = by the scanline setting */
extern int Sys_RtgScanW, Sys_RtgScanH;   /* SCANMODE=<w>x<h> (tests): the scanline mode size, 0 = 960x540 */
#ifndef NO_RTGMODE
/* the RTG play mode choice (29 Nov 2026, issue #2; amiga_sys.c, rtgfw src/rtg_mode.c) */
extern unsigned long Sys_RtgModePref;   /* the choice kept in the prefs (rtgmode=), 0 = automatic */
extern unsigned long Sys_RtgModeID;     /* the one used: the choice if usable here, else 0 */
extern char Sys_RtgModeText[24];        /* "RTG 960x540" / "Automatic" */
void Sys_RtgModeStart(const char *word);   /* at start, after the prefs: the RTGMODE word (NULL none), then the prefs, then automatic */
int  Sys_RtgModePick(void *win, void *screen);   /* the ASL requester: 1 picked, 0 cancelled, -1 no RTG board */
void Sys_RtgModeAuto(void);             /* back to automatic */
#endif
extern const char *Sys_ScanWords[SYS_SCANS];   /* prefs words: off 25 50 75 blendlight blend blendstrong */
extern const char *Sys_ToneWords[3];           /* prefs words of the Sound tone (hdmifilt): bright soft warm */
int  Sys_ParseScan(const char *v);   /* a prefs word (any case; also hard25..hard75, 0) -> SYS_SCAN_*, -1 if not one */
int  Sys_ParseTone(const char *v);   /* hdmifilt: "BRIGHT" "SOFT" "WARM" (any case) or 0-2 -> 0-2, -1 if not one */

/* Performance counters (timer.device E-clock): time in c2p (conversion plus the
 * chip RAM writes), time waiting for flips/VBlank, lines converted. */
typedef struct { unsigned long c2p_us, wait_us, c2p_lines, c2p_frames, line_bytes,
                 wait_safe_us, wait_disp_us, wait_throttle_us, throttle_calls, late_frames,
                 pal_us, palette_loads, skipped_frames,
                 aud_underruns, aud_drops,
                 c2p_lines5, c2p_lines6, c2p_clear_planes, c2p_chip_longs,
                 vs_shifts, vs_recentres, vs_searches, vs_us,
                 audit_frames, audit_bad_frames, audit_bad_groups, audit_cop_checks, audit_cop_bad,
                 flip_vb, flip_beam, show_vb, show_beam, tof_vb, bpu_sum,
                 lag_n, lag_sum, lag_min, lag_max, lag_over, ls_n, ls_off_sum, ls_off_max, ls_work_max, ls_holds, ls_rejected,
                 jr_reads, jr_frames, jr_gain_sum, jr_gain_max, jr_cost_sum, jr_cost_max, jr_ll_sum, jr_ll_n; } SysPerf;   /* agaperf: VBCounter and beam line at ChangeScreenBuffer / Sys_ShowFrame entry / WaitTOF return */
extern int Sys_Audit;      /* AUDIT argument: read every converted buffer back from chip RAM and check it, and the copper's plane pointer */
extern int Sys_VShiftOn;   /* 1 when the display opened with the vertical-shift windows (NO_VSHIFT / NOVSHIFT: 0) */
extern int Sys_WideScreen;   /* the next Sys_OpenDisplay takes the full width (menu.wide) */
extern int Sys_TallScreen;   /* the next Sys_OpenDisplay takes the full height (menu.tall) */
extern int Sys_NoVShift;   /* NOVSHIFT argument: don't use them (A/B tests) */
extern int Sys_VShiftOn_Last;   /* as Sys_VShiftOn for the last display opened (kept after closing, for the perf report) */
extern SysPerf Sys_Perf;
unsigned long Sys_Micros(void);
#include <stdio.h>
void Sys_Bench(FILE *f);   /* BENCH argument: CPU, memory and chip RAM timings */ void Sys_ChipBench(void);   /* CHIPBENCH (agaperf): chip write costs with/without an AGA screen */
void Sys_Message(const char *text);  /* requester */
/* Diagnostic log, PROGDIR:Arnold.log (T: if that fails): one line per stage of
 * the start-up and every error, flushed at once, so a failure on real
 * hardware leaves a trace. Sys_LogOpen truncates it; Sys_Log appends. */
void Sys_LogOpen(void);
void Sys_Heartbeat(long frame, long behind_us);   /* one log line about once a second */
extern int Sys_PadType;             /* 0 standard 2-button joystick, 1 CD32 pad (no auto-detection) */
extern int Sys_NoCD32;               /* NOCD32: port 2 as a plain 2-button joystick */
extern int Sys_PalAll;              /* PALALL: reload the whole palette every frame */
extern int Sys_AllLines;            /* ALLLINES: convert every line every frame (no dirty-line tracking) */
extern int Sys_SafeFlip;            /* SAFEFLIP: wait for the previous flip's messages before the next */
/* lag18 (5 Nov 2026): stick sample -> picture on the screen (lag_*, us; NO_LAGLOG: not measured).
 * Sys_LagSample: the host has just read the stick for the next frame. lag_over: frames over a whole
 * display period (their picture missed the blank / VBlank it was made for). Late start (RTG with
 * the lock; NO_LATESTART: off): ls_* (frames started late after the blank: count, offset sum / max,
 * worst work seen, holds after a frame ran late). Sys_LateMarginUs: LSMARGIN= (us, default 4000), 0 = no late start. */
void Sys_LagSample(void);
/* 1.8 (8 Nov 2026): the stick read again when the game reads it (NO_JOYREREAD, JOYREREAD=0: off).
 * Sys_LagReread: the host has just read it again; the frame's sample time moves to now. jr_*: reads
 * again, frames with one, and how much later than the frame start the last one in a frame was (us). */
void Sys_LagReread(void);
#ifndef NO_USBPADS
/* 2.1.1 (21 Nov 2026): lowlevel.library ports 2-3 (USB pads under Poseidon) only when asked for.
 * On z00p's A1200 (Poseidon 4.5, a USB mouse only) port 4 answered as a second reader of the
 * joystick port, and a CD32 pad read twice a frame by two readers went wrong. */
extern int Sys_UsbPads;
#endif
extern int Sys_JoyPortOnly;         /* Sys_ReadJoystick: port 2 only, the USB pads as at the last full read */
#ifndef NO_PAD2
/* Pad 2 (30 Nov 2026): Amiga port 1 (the mouse port) as the CPC's second joystick (joystick 1 in the
 * core: keyboard row 6, the keys 6 5 R T G F, as the CPC's joystick splitter and the Plus/GX4000's
 * second port). None by default: port 1 is never touched, so the mouse works as ever. Read once a
 * frame by Sys_ReadJoystick's full read (a CD32 port before a plain read of the other one); the
 * bits (SYS_JOY_*) in Sys_Pad2Bits. */
enum { SYS_PAD2_NONE = 0, SYS_PAD2_JOY, SYS_PAD2_CD32, SYS_PAD2_KTRL, SYS_PAD2_TYPES };
extern int Sys_Pad2Type;
extern unsigned Sys_Pad2Bits;
int Sys_ParsePad2(const char *v);   /* "NONE" "JOYSTICK" "CD32" "KTRL" (or "CD32+") or 0-3 -> SYS_PAD2_*, -1 if not one */
extern const char *const Sys_Pad2Words[SYS_PAD2_TYPES];   /* NONE JOYSTICK CD32 KTRL */
#endif
extern long Sys_LateMarginUs;
extern int Sys_LeadUs;              /* LEAD=us: AGA frames start this long before the VBlank the frame before goes up at (-1: default) */
extern int Sys_Osd, Sys_OsdSkip;     /* OSD: test-mode label in the picture's corner; skip value it shows */
/* palette entry the host keeps for the label and messages (yellow). 127, not 255 (29 Oct 2026):
 * on an 8-bit RTG screen with scanlines, entries 128-255 are the dimmed copies of 0-127, so 255
 * showed as entry 127 dimmed (the fast-forward and save state messages were black on RTG). */
#define SYS_OSD_PEN 127
void Sys_MakeDir(const char *path);   /* create a drawer if it is missing (SNAPDIR) */
void Sys_OsdMessage(const char *text);   /* save states: a short message over the picture for about 2 s (not in the chunky buffer) */
void Sys_OsdHold(const char *text);      /* 1.5 fast-forward: the same, shown until Sys_OsdRelease(text) */
void Sys_OsdRelease(const char *text);
void Sys_PacingRestart(void);             /* 1.5: the next Sys_WaitFrame restarts the schedule from now */
void Sys_AudioSkip(const unsigned char *s16stereo, int samples);   /* 1.5: a block not played, through the DC filter only */
void Sys_AudioDcState(long *v, int set);   /* save states: the sound DC filter (5 values: x l/r, y l/r, on) */
void Sys_LogStart(int argc);        /* the first line: machine, memory, start mode */
void Sys_Log(const char *fmt, ...);
void Sys_LogClose(void);

/* host_amiga.c, 2.6 (24 Dec 2026). NO_STATEID: end of file there. NO_HOST26: the second joystick's directions start
 * afresh after the menu as the first's do; F1-F4 let go while an Amiga key is down are let go on the CPC too;
 * the menu's letter keys and Help act on a press, not on its repeats */
#ifndef NO_STATEID
#define STATE_IDENT(m) state_ident(m);
#define STATE_FWD static void state_ident(const char *m); static void state_path(int slot, char *out); static void state_find(int slot, char *out);
#define STATE_OLDPATH state_oldpath
#define STATE_FIND state_find
#else
#define STATE_IDENT(m)
#define STATE_FWD
#define STATE_OLDPATH state_path
#define STATE_FIND state_path
#endif
#if !defined(NO_HOST26) && !defined(NO_PAD2)
#define JOY2_FILE static unsigned joy2_prev;
#define JOY2_BLOCK
#define JOY2_RESET joy2_prev = 0;
#else
#define JOY2_FILE
#define JOY2_BLOCK static unsigned joy2_prev;
#define JOY2_RESET
#endif
#ifndef NO_HOST26
#define HK_DOWN if (down)
#define MENU_QUAL UWORD qual = msg->Qualifier;
#define MENU_KEY if (!(qual & 0x0200))   /* IEQUALIFIER_REPEAT */
#else
#define HK_DOWN
#define MENU_QUAL
#define MENU_KEY
#endif
/* amiga_joy.c, end of file */
#ifndef NO_PADQUICK
unsigned Sys_PadQuick(void);
#define PAD_QUICK if (Sys_PadType && Sys_JoyPortOnly) m |= Sys_PadQuick(); else
#else
#define PAD_QUICK
#endif
#endif
