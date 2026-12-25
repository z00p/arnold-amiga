/* Arnold on AmigaOS: the joystick port (hardware registers, a CD32 pad read by
 * hand) and the pads lowlevel.library reports on ports 2-3. Split off amiga_sys.c
 * (split16, 30 Oct 2026). */
#include <exec/types.h>
#include <hardware/custom.h>
#include <hardware/cia.h>
#include <proto/exec.h>
#include "amiga_sys.h"
#ifndef NO_PAD2
#include <string.h>
#endif

extern struct Custom custom;
/* The NDK's struct Custom isn't volatile: at -O2 gcc dropped the 0x6f00 POTGO
 * write (a later 0xff00 overwrites it) and read POTINP once for all nine bits,
 * so the pad never entered CD32 mode (found 7 Nov 2026). Every chip register
 * goes through this. */
#define CUSTOM ((volatile struct Custom *)&custom)
extern struct CIA ciaa;

/* Joystick: the hardware port 2 (joy1dat, CIA-A fire, POTINP fire 2) as
 * AmiMSX reads it, OR'd with lowlevel.library's view of ports 0-3 (14 Oct
 * 2026: a USB pad under Poseidon only shows up through lowlevel.library's
 * joystick-port emulation, not in the hardware registers). Port 0 is skipped
 * while it holds the mouse. Red = fire 1, blue (or any other button) = fire 2. */
#include <libraries/lowlevel.h>
#include <proto/lowlevel.h>
struct Library *LowLevelBase;
static int lowlevel_tried;

static ULONG joy_last_raw[4];
ULONG Sys_JoyRaw(int port) { return port >= 0 && port < 4 ? joy_last_raw[port] : 0; }

/* CD32 pad on port 2, read by us (15 Oct 2026). On the A1200 PiStorm,
 * lowlevel.library saw z00p's KTRL CD32 pad as a game controller but only
 * ever reported the red button: on a CPU that fast its shift-register reads
 * outrun the pad. This is the usual routine games use (cf. Codetapper's
 * CD32 pad notes): pin 5 low selects CD32 mode, pin 6 (fire) becomes the
 * clock, and the 7 buttons come out one by one on pin 9 (POTINP bit 14,
 * low = pressed). Each step waits on CIA reads, which run at real Amiga
 * speed whatever the CPU. Order: blue, red, yellow, green, forward, reverse,
 * play. Returns the 7 button bits (bit set = pressed). */
#ifndef NO_CD32KIT
/* 2.0 (NO_CD32KIT: as 1.9): the read of emu-dev-docs CD32 kit 2 (kits/cd32pad/cd32read.s, from FAmiga by
 * Afrotechmods): pin 6 is written from a copy of the port byte (the image clock: WinUAE and FS-UAE follow
 * it), a 35-read latch wait, 3 + 3 CIA reads a clock pulse, the nine bits read before each pulse. Two
 * clocks, chosen in the menu: "CD32 pad" (pin 6 idles high, each pulse goes low then high) and "KTRL
 * CD32+" (lowclk: the low clock, pin 6 idles low, each pulse goes high then low). FAmiga's tests: the
 * first KTRL CD32 right with the first, the KTRL CD32+ and the Mega Multi adapter right with the second. */
/* 2.1: the latch wait is 200 CIA reads (~0.28 ms; 35 is ~50 us). On z00p's A1200 (17 Nov 2026) the KTRL
 * CD32 pad flickered green/yellow/play with 35 in AmiGameBoy and was solid with 200 (cd32pad.s 1.0's
 * value); the Mega Multi adapter wants the low clock plus 200. AmiGameBoy and AmiPCEngine ship 200.
 * NO_CD32LATCH200: 35, as 2.0. */
#ifndef CD32_LATCH
#ifndef NO_CD32LATCH200
#define CD32_LATCH 200
#else
#define CD32_LATCH 35
#endif
#endif
/* the clock pulse: CIA reads in each half (test builds: -DCD32_CLK=n; 3 = 2.0 and 2.1) */
#ifndef CD32_CLK
#define CD32_CLK 3
#endif
#ifndef NO_PAD2
/* Pad 2 (30 Nov 2026): the same read on either port. Port 2: clock = its fire line (CIA-A PRA bit 7),
 * POTGO $6f00 (pin 5 low, pin 9 input; port 1's pins high), data = POTINP bit 14. Port 1: clock = PRA
 * bit 6, POTGO $f200 (port 1's pin 5 low and pin 9 input; port 2's pins high), data = bit 10. */
static unsigned read_cd32_port(UBYTE clk, UWORD mode, UWORD data, int lowclk)
{
	volatile UBYTE *pra = &ciaa.ciapra, *ddra = &ciaa.ciaddra;
	unsigned bits = 0;
	int i, d;
	UBYTE img, dummy;
	Disable();
	img = *pra | clk;              /* the clock pin at its idle level: high, or low for the low clock */
	if (lowclk) img &= ~clk;
	*pra = img;
	*ddra |= clk;                  /* an output, held there while pin 5 falls (no clock edge) */
	*pra = img;                    /* again now it is an output (UAE takes its first level from this write) */
	CUSTOM->potgo = mode;          /* pin 5 low (CD32 mode, the pad latches), pin 9 input */
	for (d = 0; d < CD32_LATCH; d++) dummy = *pra;
	for (i = 0; i < 9; i++) {
		if (!(CUSTOM->potinp & data)) bits |= 1u << i;
		img ^= clk; *pra = img;       /* the pulse's first half */
		for (d = 0; d < CD32_CLK; d++) dummy = *pra;
		img ^= clk; *pra = img;       /* back to idle: the next bit */
		for (d = 0; d < CD32_CLK; d++) dummy = *pra;
	}
	CUSTOM->potgo = 0xff00;        /* pin 5 high again: 2-button mode */
	*ddra &= ~clk;                 /* fire line back to input */
	Enable();
	(void)dummy;
	return bits;
}
#define read_cd32_buttons(lowclk) read_cd32_port(0x80, 0x6f00, 0x4000, (lowclk))
#else
static unsigned read_cd32_buttons(int lowclk)
{
	volatile UBYTE *pra = &ciaa.ciapra, *ddra = &ciaa.ciaddra;
	unsigned bits = 0;
	int i, d;
	UBYTE img, dummy;
	Disable();
	img = *pra | 0x80;              /* pin 6 at its idle level: high, or low for the low clock */
	if (lowclk) img &= ~0x80;
	*pra = img;
	*ddra |= 0x80;                 /* an output, held there while pin 5 falls (no clock edge) */
	*pra = img;                    /* again now it is an output (UAE takes its first level from this write) */
	CUSTOM->potgo = 0x6f00;        /* port 2: pin 5 low (CD32 mode, the pad latches), pin 9 input */
	for (d = 0; d < CD32_LATCH; d++) dummy = *pra;
	for (i = 0; i < 9; i++) {
		if (!(CUSTOM->potinp & 0x4000)) bits |= 1u << i;
		img ^= 0x80; *pra = img;      /* the pulse's first half */
		for (d = 0; d < CD32_CLK; d++) dummy = *pra;
		img ^= 0x80; *pra = img;      /* back to idle: the next bit */
		for (d = 0; d < CD32_CLK; d++) dummy = *pra;
	}
	CUSTOM->potgo = 0xff00;        /* pin 5 high again: 2-button mode */
	*ddra &= ~0x80;                /* fire line back to input */
	Enable();
	(void)dummy;
	return bits;
}
#endif
#else
static unsigned read_cd32_buttons(void)
{
	/* Returns 9 bits, set = low on pin 9: the 7 buttons, then the pad's ID
	 * bits (a CD32 pad gives 8th = 0, 9th = 1 here). As AmiMSX does it
	 * (z00p's decision, 17 Oct 2026): pin 6 is driven HIGH as an output
	 * before pin 5 falls, otherwise a held red button gives a spurious clock;
	 * the edges are timed with CIA reads, which run at real Amiga speed
	 * whatever the CPU. Order: blue, red, yellow, green, forward, reverse,
	 * play. */
	volatile UBYTE *pra = &ciaa.ciapra, *ddra = &ciaa.ciaddra;
	unsigned bits = 0;
	int i, d;
	UBYTE dummy;
	Disable();
	*pra |= 0x80;                  /* clock high first... */
	*ddra |= 0x80;                 /* ...then port 2 fire line as an output */
	for (d = 0; d < 4; d++) dummy = *pra;
	CUSTOM->potgo = 0x6f00;        /* port 2: pin 5 output low (CD32 mode), pin 9 input */
	for (d = 0; d < 25; d++) dummy = *pra;
	for (i = 0; i < 9; i++) {
		for (d = 0; d < 10; d++) dummy = *pra;
		if (!(CUSTOM->potinp & 0x4000)) bits |= 1u << i;
		*pra &= ~0x80;             /* clock pulse: next bit */
		for (d = 0; d < 4; d++) dummy = *pra;
		*pra |= 0x80;
	}
	*ddra &= ~0x80;                /* fire line back to input */
	CUSTOM->potgo = 0xff00;        /* pin 5 high again: 2-button mode */
	Enable();
	(void)dummy;
	return bits;
}
#endif

/* Joystick port 2 (lowlevel.library port 1). No auto-detection (z00p's
 * decision, 17 Oct 2026, after AmiMSX: lowlevel.library's CD32 detection was
 * wrong for his adapters and even for a plain joystick, and a plain joystick
 * read as a CD32 pad has its fire line driven as a clock, so nothing works).
 * - Sys_PadType 0, standard: the hardware registers as AmiMSX reads them
 *   (joy1dat, CIA-A fire, POTINP fire 2 on pin 9 or pin 5). Pin 6 is never
 *   driven, so a plain joystick sees no probe at all.
 * - Sys_PadType 1, CD32 pad: directions from joy1dat, the buttons from
 *   read_cd32_buttons(), no ID check. Red = fire 1; blue, green, yellow = fire 2.
 * Game controllers lowlevel.library reports on ports 2-3 (USB pads under
 * Poseidon) are OR'd in either way. */
int Sys_PadType;                    /* 0 standard, 1 CD32 pad (menu / PAD= / prefs pad=) */
int Sys_NoCD32;                     /* NOCD32: kept for old scripts, same as PAD=0 */
static int pad_logged = -1;
/* 1.8 (8 Nov 2026): the two ReadJoyPort calls cost about 0.4 ms on the PiStorm A1200 (measured, with
 * Poseidon). Sys_JoyPortOnly (the read again at the game's read): port 2's hardware only, with the
 * USB pads' bits from the frame start's read (ll_bits); USB pads only change at Poseidon's own rate. */
int Sys_JoyPortOnly;
#ifndef NO_USBPADS
int Sys_UsbPads;                    /* menu "USB pads", USBPADS=, prefs usbpads= (2.1.1) */
#endif
static unsigned ll_bits;
#ifndef NO_PAD2
/* Pad 2 (30 Nov 2026): Amiga port 1 into the CPC's second joystick. SYS_PAD2_NONE (the default): port 1
 * is never read or driven here (it is the mouse). Joystick: joy0dat, fire 1 on CIA-A PRA bit 6, fire 2
 * on pin 9 (POTINP bit 10) or pin 5 (bit 8). CD32 pad / KTRL CD32+: the CD32 read on port 1 (normal or
 * low clock), the buttons mapped as port 2's. Read only by the full read (once a frame): the CPC scans
 * joystick 2 with the keyboard (row 6), so there is no row-9 moment to read it again at. */
int Sys_Pad2Type;
unsigned Sys_Pad2Bits;
const char *const Sys_Pad2Words[SYS_PAD2_TYPES] = { "NONE", "JOYSTICK", "CD32", "KTRL" };
int Sys_ParsePad2(const char *v)
{
	static const char *const alt[SYS_PAD2_TYPES] = { "OFF", "JOY", "CD32PAD", "CD32+" };
	char w[12];
	int i;
	for (i = 0; v[i] && i < (int)sizeof w - 1; i++) w[i] = (v[i] >= 'a' && v[i] <= 'z') ? v[i] - 32 : v[i];
	w[i] = 0;
	if (w[0] >= '0' && w[0] <= '3' && !w[1]) return w[0] - '0';
	for (i = 0; i < SYS_PAD2_TYPES; i++) if (!strcmp(w, Sys_Pad2Words[i]) || !strcmp(w, alt[i])) return i;
	return -1;
}
static int pad2_logged = -1;
#ifndef NO_PAD2ID
static int pad2_quiet;               /* logged once: port 1 set to a CD32 pad, nothing answering */
#endif
static unsigned read_port1(void)
{
	unsigned m = 0;
	UWORD j = CUSTOM->joy0dat;
	if (pad2_logged != Sys_Pad2Type) {
		static const char *const what[SYS_PAD2_TYPES] = { "not read (the mouse)", "a standard 2-button joystick",
			"a CD32 pad", "a CD32 pad, the low clock (KTRL CD32+)" };
		pad2_logged = Sys_Pad2Type;
		Sys_Log("joystick: port 1 (CPC joystick 2) %s", what[Sys_Pad2Type >= 0 && Sys_Pad2Type < SYS_PAD2_TYPES ? Sys_Pad2Type : 0]);
	}
	if (j & 0x0002) m |= SYS_JOY_RIGHT;
	if (j & 0x0200) m |= SYS_JOY_LEFT;
	if (((j >> 1) ^ j) & 0x0001) m |= SYS_JOY_DOWN;
	if (((j >> 9) ^ (j >> 8)) & 0x0001) m |= SYS_JOY_UP;
	if (Sys_Pad2Type >= SYS_PAD2_CD32) {
		unsigned b = read_cd32_port(0x40, 0xf200, 0x0400, Sys_Pad2Type == SYS_PAD2_KTRL);
		joy_last_raw[0] = b;
#ifndef NO_PAD2ID
		/* 15 Dec 2026 (A1200, BASIC typed an endless 6: CPC joystick 2 up): with nothing on port 1,
		 * or the mouse, joy0dat is the mouse counters, read as directions. A CD32 pad answers the
		 * read with its ID in the 8th and 9th bits (8th high, 9th low: bits 0x180 = 0x100, as
		 * padtest); without that answer port 1 gives nothing this frame, directions and buttons
		 * (a plain stick there: Pad 2 = Joystick). So the old "all 7 = a plain pad" case can't
		 * come here: all 7 held on a real CD32 pad are all 7 buttons. NO_PAD2ID: as 2.2. */
		if ((b & 0x180) != 0x100) {
			if (!pad2_quiet) { pad2_quiet = 1; Sys_Log("joystick: port 1 is set to a CD32 pad but nothing answers as one (raw %03x): port 1 not used until one does", b); }
			return 0;
		}
		if (b & 0x02) m |= SYS_JOY_FIRE1;                    /* red */
		if (b & (0x01 | 0x04 | 0x08)) m |= SYS_JOY_FIRE2;   /* blue, yellow, green */
#else
		if ((b & 0x7F) == 0x7F) m |= SYS_JOY_FIRE2;   /* all 7: a plain pad (as port 2) */
		else {
			if (b & 0x02) m |= SYS_JOY_FIRE1;                    /* red */
			if (b & (0x01 | 0x04 | 0x08)) m |= SYS_JOY_FIRE2;   /* blue, yellow, green */
		}
#endif
	} else {
		if (!(ciaa.ciapra & 0x40)) m |= SYS_JOY_FIRE1;
		CUSTOM->potgo = 0xff00;
		if (!(CUSTOM->potinp & 0x0400) || !(CUSTOM->potinp & 0x0100)) m |= SYS_JOY_FIRE2;
	}
	return m;
}
#endif
unsigned Sys_ReadJoystick(void)
{
	unsigned m = 0;
	int port;
	UWORD j = CUSTOM->joy1dat;
#ifndef NO_PAD2
	/* a CD32 port is read BEFORE any plain read of the other port (AmiPCEngine 2.4: a plain read of
	 * port 1 just before the CD32 read of port 2 left a KTRL pad in its joystick mode): a CD32 pad on
	 * port 1 with a plain stick on port 2 is read first; otherwise port 2 first, port 1 after it */
	int p1first = !Sys_JoyPortOnly && Sys_Pad2Type >= SYS_PAD2_CD32 && !Sys_PadType;
	if (p1first) Sys_Pad2Bits = read_port1();
#endif
	if (!lowlevel_tried) {
		lowlevel_tried = 1;
		LowLevelBase = OpenLibrary((STRPTR)"lowlevel.library", 39);
		Sys_Log("joystick: lowlevel.library %s", LowLevelBase ? "open (USB pads on ports 2-3)" : "not available");
	}
	if (Sys_NoCD32) Sys_PadType = 0;
	if (pad_logged != Sys_PadType) {
		pad_logged = Sys_PadType;
#ifndef NO_CD32KIT
		Sys_Log("joystick: port 2 read as %s", Sys_PadType == 2 ? "a CD32 pad, the low clock (KTRL CD32+)" : Sys_PadType ? "a CD32 pad" : "a standard 2-button joystick");
#else
		Sys_Log("joystick: port 2 read as %s", Sys_PadType ? "a CD32 pad" : "a standard 2-button joystick");
#endif
	}
	if (j & 0x0002) m |= SYS_JOY_RIGHT;
	if (j & 0x0200) m |= SYS_JOY_LEFT;
	if (((j >> 1) ^ j) & 0x0001) m |= SYS_JOY_DOWN;
	if (((j >> 9) ^ (j >> 8)) & 0x0001) m |= SYS_JOY_UP;
	PAD_QUICK if (Sys_PadType) {
#ifndef NO_CD32KIT
		unsigned b = read_cd32_buttons(Sys_PadType == 2);
#else
		unsigned b = read_cd32_buttons();
#endif
		joy_last_raw[1] = b;
#ifndef NO_CD32PLAIN
		/* 1.8 (emu-dev-docs cross-review, as AmiMSX): a plain pad answers every clock with the
		 * same level, so fire 2 held reads as all 7 buttons (red = fire 1 too). All 7 at once:
		 * taken as a plain pad, fire 2 only (pin 9; its fire 1 can't be read while pin 6 is the
		 * clock). A real CD32 pad with all 7 held reads the same way. */
		if ((b & 0x7F) == 0x7F) m |= SYS_JOY_FIRE2;
		else
#endif
		{
			if (b & 0x02) m |= SYS_JOY_FIRE1;                    /* red */
			if (b & (0x01 | 0x04 | 0x08)) m |= SYS_JOY_FIRE2;   /* blue, yellow, green */
		}
	} else {
		if (!(ciaa.ciapra & 0x80)) m |= SYS_JOY_FIRE1;
		CUSTOM->potgo = 0xff00;
		/* fire 2 on pin 9 (Amiga standard) or pin 5 (as AmiMSX reads it; some 2-button pads) */
		if (!(CUSTOM->potinp & 0x4000) || !(CUSTOM->potinp & 0x1000)) m |= SYS_JOY_FIRE2;
	}
#ifndef NO_PAD2
	if (!Sys_JoyPortOnly && !p1first) Sys_Pad2Bits = Sys_Pad2Type > SYS_PAD2_NONE ? read_port1() : 0;
#endif
#ifndef NO_USBPADS
	if (LowLevelBase && !Sys_JoyPortOnly && Sys_UsbPads) {
#else
	if (LowLevelBase && !Sys_JoyPortOnly) {
#endif
		unsigned long ll0 = Sys_Micros();
		unsigned ll = 0;
		for (port = 2; port < 4; port++) {
			ULONG v = ReadJoyPort(port);
			ULONG type = v & JP_TYPE_MASK;
			if (v != joy_last_raw[port]) joy_last_raw[port] = v;
			if (type != JP_TYPE_GAMECTLR && type != JP_TYPE_JOYSTK) continue;
			if (v & JPF_JOY_UP) ll |= SYS_JOY_UP;
			if (v & JPF_JOY_DOWN) ll |= SYS_JOY_DOWN;
			if (v & JPF_JOY_LEFT) ll |= SYS_JOY_LEFT;
			if (v & JPF_JOY_RIGHT) ll |= SYS_JOY_RIGHT;
			if (v & JPF_BUTTON_RED) ll |= SYS_JOY_FIRE1;
			if (v & (JPF_BUTTON_BLUE | JPF_BUTTON_GREEN | JPF_BUTTON_YELLOW)) ll |= SYS_JOY_FIRE2;
		}
		ll_bits = ll;
		Sys_Perf.jr_ll_sum += Sys_Micros() - ll0;
		Sys_Perf.jr_ll_n++;
	}
	return m | ll_bits;
}

#ifndef NO_PADQUICK
/* 24 Dec 2026 (2.6): the read again at the game's read, up to 4 a frame, takes only the directions and fire 1 of a
 * CD32 pad. Between two full reads pin 5 is high, so the pad is a plain joystick with red on the fire line: one CIA
 * read instead of the ~0.6 ms with interrupts off that the seven buttons take. Fire 2 (blue, yellow, green) stays as
 * the frame's full read had it. NO_PADQUICK: a full read each time. */
unsigned Sys_PadQuick(void)
{
	unsigned b = joy_last_raw[1], m = 0;
	if ((b & 0x7F) == 0x7F) return SYS_JOY_FIRE2;   /* all 7: a plain pad with fire 2 held, as in the full read */
	if (!(ciaa.ciapra & 0x80)) m |= SYS_JOY_FIRE1;
	if (b & (0x01 | 0x04 | 0x08)) m |= SYS_JOY_FIRE2;
	return m;
}
#endif
