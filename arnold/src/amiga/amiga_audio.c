/* Arnold on AmigaOS: Paula sound (audio.device channels 0 and 1, the queue of
 * blocks and the interrupt that feeds them), and the sound's DC filter for save
 * states and fast-forward. Split off amiga_sys.c (split16, 30 Oct 2026). */
#include <exec/types.h>
#include <exec/memory.h>
#include <hardware/custom.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <string.h>
#ifdef SOUNDMENU
#include <stdio.h>
#include <intuition/intuition.h>
#endif
#include "amiga_sys.h"
#include "amiga_sys_priv.h"

extern struct Custom custom;

/* ---- sound ---- */
/* Paula, channels 0 (left) and 1 (right), 8-bit signed (14 Oct 2026 rewrite).
 * The emulation makes one block a CPC frame (444 samples). A frame of the PAL
 * display is 313 x 227 = 71051 colour clocks; at period 160 a block lasts
 * 71040, so one block per VBlank keeps Paula fed at the display's pace. Blocks
 * go into a small queue; a VBlank interrupt server hands the oldest one to
 * Paula (it is latched when the playing block ends). No block ready (the
 * emulation is behind): Paula repeats the last one. Queue full (it caught up in
 * a burst): the oldest waiting block is dropped. Both are counted (Sys_Perf). */
#include <devices/audio.h>
#include <hardware/dmabits.h>
#include <hardware/intbits.h>
#include <exec/interrupts.h>
#include "audio_conv.h"
#define ABUFS 4                       /* playing + handed over + up to 2 queued */
static struct MsgPort *audport;
static struct IOAudio *audio;
static int aud_open, aud_n;
static UBYTE *aud_buf[2][ABUFS];      /* [channel][slot] in chip RAM */
/* sonic16 (3 Nov 2026): with the RTG frames timed to the HDMI refresh (Sys_PaceLock, RTGLOCK=2 with
 * Paula) the CPC makes 444 samples every 20000 us, 0.14% more than Paula's 444 x 160 colour clocks
 * play. While a block waits (2 waiting is "full": one dropped), the next loses its last 2 samples
 * (one sample in ~450, on a third of the blocks), so the queue holds instead of a whole block
 * being dropped every ~14 s.
 * aud_len: each slot's length in words, latched with its pointer. */
static UWORD aud_len[ABUFS];
static unsigned long aud_trims;
static UBYTE aud_map[] = { 3 };       /* channels 0 and 1 */
static volatile int aud_rd, aud_wr, aud_run;
static volatile unsigned long aud_irqs;
volatile int Sys_AudioCount;                      /* amiga_sys_priv.h: Sys_Heartbeat logs the queue */
volatile unsigned long Sys_AudioUnderruns, Sys_AudioDrops;
static struct Interrupt aud_vbint;
static int aud_vbint_added;
/* 19 Oct 2026: on a display that isn't 50 Hz the VBlank can't pace Paula, so
 * the blocks are handed over by channel 0's own interrupt instead: Paula
 * raises it when it latches a block (the start of its playback), and the
 * pointer written then is latched when that block ends. The rate is then
 * Paula's own: samples x period colour clocks a block. aud_mode 0 = VBlank
 * server (PAL, as tuned), 1 = audio interrupt. */
static int aud_mode, aud_first;
static struct Interrupt aud_int, *aud_oldint;

/* HDMI sound (Nov 2026, branch hdmiahi): Sys_AudioAhi set (menu, RTG screen only) sends
 * the sound to AHI, mode 001f0012 = emu68hdmi.audio 16 bit low latency. SetEnv ArnoldAHI
 * <mode id in hex> tries another mode, on any screen. No AHI or no driver: Paula. */
int Sys_AudioAhi;
#ifdef SOUNDMENU
/* The Sound menu (13 Dec 2026): Sound Output AHI in any mode (Sys_AudioAhiMode, 0 = AHI Prefs' default),
 * on the AGA and the RTG screen; the ArnoldAHI variable is not read. What happened is kept for the
 * menu's "Sound: ..." line: Sys_AudioWhy and the mode's name. */
unsigned long Sys_AudioAhiMode;
int Sys_AudioWhy;
char Sys_AudioAhiName[48];
static int aud_want_period, aud_want_samples, aud_want_int;   /* the last Sys_AudioOpen's: Paula takes over with them */
#endif

/* Sound tone (hdmifilt, 4 Nov 2026): a low-pass on the sound before it goes out, the same on
 * Paula and HDMI. 0 bright, as made; 1 soft (the default), a 6 dB/oct low-pass at 4.5 kHz
 * (about the A500's fixed filter); 2 warm, a 12 dB/oct Butterworth at 3275 Hz (the A1200's
 * power-LED filter). Bilinear transform at 22168 Hz, coefficients x 16384. Paula at 0 is the
 * 8-bit conversion as before (Audio_SplitTo8, the same as the headless build's). So that the
 * setting sounds the same on both outputs, the A1200's own LED filter is switched off while
 * Paula plays (led_filter_off) and put back as it was when the sound stops. */
int Sys_AudioTone = 1;
#include <hardware/cia.h>
extern struct CIA ciaa;
static int led_saved = -1;            /* CIA-A PRA bit 1 (0: LED bright, filter on) as it was; -1: not switched */

static void led_filter_off(void)
{
	Disable();
	if (led_saved < 0) { led_saved = ciaa.ciapra & CIAF_LED; ciaa.ciapra |= CIAF_LED; }
	Enable();
}

static void led_filter_back(void)
{
	Disable();
	if (led_saved >= 0) { if (led_saved) ciaa.ciapra |= CIAF_LED; else ciaa.ciapra &= ~CIAF_LED; led_saved = -1; }
	Enable();
}

#if !defined(NO_SNDLUT_FIX) && !defined(NO_SNDUNIPOLAR)
#define USE_TONE
struct Tone { long x1[2], x2[2], y1[2], y2[2]; };   /* last inputs and outputs per side */
static struct Tone tone_hdmi, tone_paula;

/* Audio_DcBlock with the sound kept in 16 bits */
static long audio_dc16(int side, long x)
{
	long y, o;
	if (!Audio_DcOn) { Audio_DcOn = 1; Audio_DcX[0] = Audio_DcX[1] = x; Audio_DcY[0] = Audio_DcY[1] = 0; }
	y = Audio_DcY[side] + ((x - Audio_DcX[side]) << 8) - (Audio_DcY[side] >> 8);
	Audio_DcX[side] = x; Audio_DcY[side] = y;
	o = (y + 128) >> 8;
	if (o > 32767) o = 32767; else if (o < -32768) o = -32768;
	return o;
}

static long audio_tone(struct Tone *t, int k, int side, long x)
{
	long y;
	switch (k) {
	case 1: y = (6973L * (x + t->x1[side]) + 2437L * t->y1[side] + 8192) >> 14; break;
	case 2: y = (2096L * (x + 2 * t->x1[side] + t->x2[side]) + 12538L * t->y1[side] - 4539L * t->y2[side] + 8192) >> 14; break;
	default: y = x; break;
	}
	if (y > 32767) y = 32767; else if (y < -32768) y = -32768;
	t->x2[side] = t->x1[side]; t->x1[side] = x;
	t->y2[side] = t->y1[side]; t->y1[side] = y;
	return y;
}

/* Paula's two 8-bit channels of a block, through the tone */
static void paula_split(const unsigned short *s16, signed char *l, signed char *r, int samples)
{
	int i;
	long a, b;
	if (!Sys_AudioTone) { Audio_SplitTo8(s16, l, r, samples); return; }
	for (i = 0; i < samples; i++) {
		a = (audio_tone(&tone_paula, Sys_AudioTone, 0, audio_dc16(0, (long)s16[2 * i])) + 64) >> 7;
		b = (audio_tone(&tone_paula, Sys_AudioTone, 1, audio_dc16(1, (long)s16[2 * i + 1])) + 64) >> 7;
		l[i] = (signed char)(a > 127 ? 127 : a < -128 ? -128 : a);
		r[i] = (signed char)(b > 127 ? 127 : b < -128 ? -128 : b);
	}
}
#else
#define paula_split Audio_SplitTo8
#endif

#if !defined(NO_AHI) && !defined(NO_SNDLUT_FIX) && !defined(NO_SNDUNIPOLAR)
#define USE_AHI
static int  Ahi_Open(int period, int samples);
static void Ahi_Close(void);
static void Ahi_Queue(const unsigned short *s16, int samples);
static void Ahi_Pause(void);
static int ahi_on;
#ifdef SOUNDMENU
static int  ahi_stalled(void);
static void ahi_fallback(void);
#endif
#endif

static void aud_feed(void)
{
	if (aud_run) {
		if (Sys_AudioCount > 0) {
			custom.aud[0].ac_ptr = (UWORD *)aud_buf[0][aud_rd];
			custom.aud[1].ac_ptr = (UWORD *)aud_buf[1][aud_rd];
			custom.aud[0].ac_len = aud_len[aud_rd]; custom.aud[1].ac_len = aud_len[aud_rd];
			aud_rd = (aud_rd + 1) % ABUFS;
			Sys_AudioCount--;
		} else if (aud_first)
			aud_first = 0;   /* the start: nothing queued behind the first block yet */
		else
			Sys_AudioUnderruns++;
	}
}

static LONG aud_vblank(register APTR data __asm("a1"))
{
	aud_feed();
	return 0;
}

/* exec interrupt handler (SetIntVector): must clear its request itself */
static void aud_handler(register APTR data __asm("a1"))
{
	custom.intreq = INTF_AUD0;
	aud_irqs++;
	aud_feed();
}

unsigned long Sys_AudioIrqs(void) { return aud_irqs; }
int Sys_AudioAhiOn(void)
{
#ifdef USE_AHI
	return ahi_on;
#else
	return 0;
#endif
}

int Sys_AudioOpen(int period, int samples, int audint)
{
	int c, b;
	if (aud_open) return 1;
#ifdef SOUNDMENU
	aud_want_period = period; aud_want_samples = samples; aud_want_int = audint;
#endif
#ifdef USE_AHI
	if (Ahi_Open(period, samples)) return 1;
#endif
	aud_mode = audint;
	if (samples & 1) samples--;
	aud_n = samples;
	audport = CreateMsgPort();
	if (!audport) return 0;
	audio = (struct IOAudio *)CreateIORequest(audport, sizeof(struct IOAudio));
	if (!audio) { DeleteMsgPort(audport); audport = NULL; return 0; }
	audio->ioa_Request.io_Message.mn_Node.ln_Pri = 127;   /* don't let others steal them */
	audio->ioa_Request.io_Command = ADCMD_ALLOCATE;
	audio->ioa_Request.io_Flags = ADIOF_NOWAIT;
	audio->ioa_AllocKey = 0;
	audio->ioa_Data = aud_map;
	audio->ioa_Length = sizeof(aud_map);
	if (OpenDevice("audio.device", 0, (struct IORequest *)audio, 0) != 0) {
		Sys_Log("audio: audio.device channels 0+1 not free");
		DeleteIORequest((struct IORequest *)audio); audio = NULL;
		DeleteMsgPort(audport); audport = NULL;
		return 0;
	}
	aud_open = 1;
	for (c = 0; c < 2; c++) for (b = 0; b < ABUFS; b++) {
		aud_buf[c][b] = AllocMem(aud_n, MEMF_CHIP | MEMF_CLEAR);
		if (!aud_buf[c][b]) { Sys_Log("audio: no chip RAM for buffers"); AUD_UNHOOKED Sys_AudioClose(); return 0; }
	}
	custom.aud[0].ac_per = period; custom.aud[1].ac_per = period;
	custom.aud[0].ac_vol = 64;     custom.aud[1].ac_vol = 64;
	custom.aud[0].ac_len = aud_n >> 1; custom.aud[1].ac_len = aud_n >> 1;
	for (b = 0; b < ABUFS; b++) aud_len[b] = aud_n >> 1;
	aud_trims = 0;
	aud_rd = aud_wr = Sys_AudioCount = 0; aud_run = 0;
	if (aud_mode) {
		aud_int.is_Node.ln_Type = NT_INTERRUPT;
		aud_int.is_Node.ln_Pri = 0;
		aud_int.is_Node.ln_Name = (char *)"Arnold audio";
		aud_int.is_Data = NULL;
		aud_int.is_Code = (VOID (*)())aud_handler;
		custom.intena = INTF_AUD0;
		custom.intreq = INTF_AUD0;
		aud_oldint = SetIntVector(INTB_AUD0, &aud_int);
		custom.intena = INTF_SETCLR | INTF_AUD0;
	} else {
		aud_vbint.is_Node.ln_Type = NT_INTERRUPT;
		aud_vbint.is_Node.ln_Pri = 0;
		aud_vbint.is_Node.ln_Name = (char *)"Arnold audio";
		aud_vbint.is_Data = NULL;
		aud_vbint.is_Code = (VOID (*)())aud_vblank;
		AddIntServer(INTB_VERTB, &aud_vbint);
		aud_vbint_added = 1;
	}
	Sys_Log("audio: open, period %d, %d samples a block, fed by %s, chip clock %lu Hz", period, samples,
		aud_mode ? "the audio interrupt" : "the VBlank", Sys_ChipClock());
	return 1;
}

void Sys_AudioClose(void)
{
	int c, b;
#ifdef USE_AHI
	if (ahi_on) { Ahi_Close(); return; }
#endif
	if (!aud_open) return;
	if (aud_trims) Sys_Log("audio: %lu blocks played 2 samples short (frames timed to the HDMI refresh)", aud_trims);
	aud_run = 0;
	led_filter_back();
	if (aud_vbint_added) { RemIntServer(INTB_VERTB, &aud_vbint); aud_vbint_added = 0; }
	custom.dmacon = DMAF_AUD0 | DMAF_AUD1;   /* clear */
	if (aud_mode) {
		custom.intena = INTF_AUD0;
		SetIntVector(INTB_AUD0, aud_oldint);
		custom.intreq = INTF_AUD0;
		aud_oldint = NULL; aud_mode = 0;
	}
	custom.aud[0].ac_vol = 0; custom.aud[1].ac_vol = 0;
	for (c = 0; c < 2; c++) for (b = 0; b < ABUFS; b++)
		if (aud_buf[c][b]) { FreeMem(aud_buf[c][b], aud_n); aud_buf[c][b] = NULL; }
	if (audio) { CloseDevice((struct IORequest *)audio); DeleteIORequest((struct IORequest *)audio); audio = NULL; }
	if (audport) { DeleteMsgPort(audport); audport = NULL; }
	aud_open = 0;
}

void Sys_AudioQueue(const unsigned char *s16, int samples)
{
	int slot;
#ifdef USE_AHI
#ifdef SOUNDMENU
	if (ahi_on && ahi_stalled()) ahi_fallback();   /* AHI stopped: Paula from this block */
#endif
	if (ahi_on) { Ahi_Queue((const unsigned short *)s16, samples); return; }
#endif
	if (!aud_open) return;
	if (samples > aud_n) samples = aud_n;
	Disable();
	if (Sys_AudioCount >= ABUFS - 2) {             /* full: drop the oldest waiting block */
		aud_rd = (aud_rd + 1) % ABUFS;
		Sys_AudioCount--;
		Sys_AudioDrops++;
	}
	slot = aud_wr;
	Enable();
	/* Slots in use: the block playing, the one handed over at the last VBlank
	 * (latched when the playing one ends) and the queue; with the queue kept
	 * below ABUFS - 2 the slot at aud_wr is none of them. */
	if (Sys_PaceLock && aud_mode && Sys_AudioCount >= 1 && samples == aud_n) {   /* sonic16: see aud_len */
		paula_split((const unsigned short *)s16, (signed char *)aud_buf[0][slot], (signed char *)aud_buf[1][slot], samples - 2);
		aud_len[slot] = (samples - 2) >> 1;
		aud_trims++;
	} else {
	aud_len[slot] = aud_n >> 1;
	paula_split((const unsigned short *)s16, (signed char *)aud_buf[0][slot], (signed char *)aud_buf[1][slot], samples);
	if (samples < aud_n) {                    /* short block: hold the last level */
		memset(aud_buf[0][slot] + samples, samples ? aud_buf[0][slot][samples - 1] : 0, aud_n - samples);
		memset(aud_buf[1][slot] + samples, samples ? aud_buf[1][slot][samples - 1] : 0, aud_n - samples);
	}
	}
#ifdef SOUNDQ_DUMP
	/* soundq verification builds only: every block as Paula gets it (left then
	   right, 8-bit signed) to PROGDIR:audio.raw, to compare with the headless WAV */
	{ static BPTR fh; static int tried;
	  if (!tried) { tried = 1; fh = Open((STRPTR)"PROGDIR:audio.raw", MODE_NEWFILE); }
	  if (fh) { Write(fh, aud_buf[0][slot], samples); Write(fh, aud_buf[1][slot], samples); Flush(fh); }
	  { static BPTR f16; static int tried16;   /* and the core's 16-bit block (big-endian) */
	    if (!tried16) { tried16 = 1; f16 = Open((STRPTR)"PROGDIR:audio16.raw", MODE_NEWFILE); }
	    if (f16) { Write(f16, (APTR)s16, samples * 4); Flush(f16); } } }
#endif
	Disable();
	aud_wr = (aud_wr + 1) % ABUFS;
	Sys_AudioCount++;
	if (!aud_run) {
		/* start: this block plays at once, the server feeds the rest */
		custom.aud[0].ac_ptr = (UWORD *)aud_buf[0][slot];
		custom.aud[1].ac_ptr = (UWORD *)aud_buf[1][slot];
		custom.aud[0].ac_len = aud_len[slot]; custom.aud[1].ac_len = aud_len[slot];
		aud_rd = aud_wr; Sys_AudioCount = 0;
		aud_first = 1;
		if (aud_mode) custom.intreq = INTF_AUD0;
		custom.dmacon = DMAF_SETCLR | DMAF_MASTER | DMAF_AUD0 | DMAF_AUD1;
		if (aud_mode) custom.intena = INTF_SETCLR | INTF_AUD0;   /* off while paused, see Sys_AudioPause */
		aud_run = 1;
		led_filter_off();
	}
	Enable();
	Sys_Perf.aud_underruns = Sys_AudioUnderruns;
	Sys_Perf.aud_drops = Sys_AudioDrops;
}

void Sys_AudioPause(void)
{
#ifdef USE_AHI
	if (ahi_on) { Ahi_Pause(); return; }
#endif
	if (!aud_open) return;
	Disable();
	aud_run = 0;
	aud_rd = aud_wr = Sys_AudioCount = 0;
	/* 19 Oct 2026 (NTSC menu shear on z00p's A1200): with the audio DMA off,
	 * an enabled AUD0 interrupt doesn't stop. Paula drops to manual mode and
	 * asks for a new word every sample period once the handler clears the
	 * request: about 22000 level-4 interrupts a second for as long as the
	 * menu was up (70000 counted in one WinUAE menu visit). They hold off the
	 * level-3 VBlank work of graphics and Intuition. So the interrupt is
	 * switched off here, and Sys_AudioQueue switches it on again with the DMA. */
	if (aud_mode) custom.intena = INTF_AUD0;
	custom.dmacon = DMAF_AUD0 | DMAF_AUD1;
	if (aud_mode) custom.intreq = INTF_AUD0;
	Enable();
	led_filter_back();
}

/* Save states (1.4, 28 Oct 2026; host_amiga.c): the DC filter of the sound
 * (audio_conv.h, above) is part of a state so the sound after a load is the same
 * to the sample. */
void Sys_AudioDcState(long *v, int set)
{
#if !defined(NO_SNDLUT_FIX) && !defined(NO_SNDUNIPOLAR)
	if (set) { Audio_DcX[0] = v[0]; Audio_DcX[1] = v[1]; Audio_DcY[0] = v[2]; Audio_DcY[1] = v[3]; Audio_DcOn = (int)v[4]; }
	else { v[0] = Audio_DcX[0]; v[1] = Audio_DcX[1]; v[2] = Audio_DcY[0]; v[3] = Audio_DcY[1]; v[4] = Audio_DcOn; }
#else
	if (!set) v[0] = v[1] = v[2] = v[3] = v[4] = 0;
#endif
}

/* Fast-forward (1.5, 28 Oct 2026; host_amiga.c): a block that is not played still
 * goes through the DC filter, so the sound after fast-forward is the same to the
 * sample as in a run without it. */
void Sys_AudioSkip(const unsigned char *s16, int samples)
{
	static signed char l[1024], r[1024];
	if (samples > 1024) samples = 1024;
	Audio_SplitTo8((const unsigned short *)s16, l, r, samples);
}

#ifdef USE_AHI
/* AHI back end: the frame's block in 16 bits, after the same DC filter as Paula's, in a
 * ring of slots in fast RAM played as one dynamic sound. SoundFunc runs when a slot
 * starts and queues the next, as Paula latches its pointer: no block ready, the slot
 * repeats. AHI's clock isn't the frame's, so the rate moves 0.2% to hold the queue. */
#include <devices/ahi.h>
#include <dos/var.h>
#include <proto/ahi.h>
#define AHI_HDMI_MODE 0x001f0012
#define AHI_SLOTS 8
#define AHI_START 2                   /* blocks queued before the sound starts */
#define AHI_QMAX  4
struct Library *AHIBase;
static struct MsgPort *ahi_port;
static struct AHIRequest *ahi_io;
static struct AHIAudioCtrl *ahi_ctrl;
static struct Hook ahi_hook;
static WORD *ahi_buf;
static int ahi_n, ahi_dev;
static volatile int ahi_rd, ahi_wr, ahi_run;
static ULONG ahi_rate;
static volatile ULONG ahi_base;       /* sonic16: the rate for frames timed to the HDMI refresh (0: ahi_rate) */
#ifdef SOUNDMENU
/* the watchdog: SoundFunc runs at each slot's start (a repeat too), so no call in AHI_STALL frames
 * means AHI stopped; fewer calls than 1 in 4 frames over the run means a mode that mixes in big bursts */
#define AHI_STALL 25
static volatile ULONG ahi_hooks;
static ULONG ahi_seen, ahi_frames, ahi_quiet;
static int ahi_skip;                  /* Paula taking over: Sys_AudioOpen doesn't try AHI */
#endif
static ULONG ahi_sound(register struct Hook *h __asm("a0"), register struct AHIAudioCtrl *c __asm("a2"),
	register struct AHISoundMessage *m __asm("a1"))
{
	if (ahi_run) {
#ifdef SOUNDMENU
		ahi_hooks++;
#endif
		if (Sys_AudioCount > 0) {
			AHI_SetSound(0, 0, ahi_rd * ahi_n, ahi_n, c, AHISF_NONE);
			ahi_rd = (ahi_rd + 1) % AHI_SLOTS;
			Sys_AudioCount--;
		} else
			Sys_AudioUnderruns++;
		{ ULONG r = ahi_base ? ahi_base : ahi_rate;
		AHI_SetFreq(0, Sys_AudioCount < 1 ? r - r / 500 : Sys_AudioCount > 2 ? r + r / 500 : r, c, AHISF_NONE); }
	}
	return 0;
}

static int Ahi_Open(int period, int samples)
{
	static struct AHISampleInfo si;
	char v[16], *p;
	ULONG mode = 0, maxplay = 0;
#ifdef SOUNDMENU
	if (!Sys_AudioAhi || ahi_skip) return 0;
	mode = Sys_AudioAhiMode;          /* 0 = AHI_DEFAULT_ID */
	Sys_AudioWhy = SYS_SND_OK; Sys_AudioAhiName[0] = 0;
	(void)v; (void)p;
#else
	if (GetVar((STRPTR)"ArnoldAHI", (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) > 0) {
		for (p = v; *p >= '0'; p++) mode = (mode << 4) | (*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10);
	} else if (Sys_AudioAhi)
		mode = AHI_HDMI_MODE;
	else
		return 0;
#endif
	if (samples & 1) samples--;
	ahi_n = samples;
	ahi_rate = Sys_ChipClock() / period; ahi_base = 0;
	ahi_buf = AllocMem(AHI_SLOTS * ahi_n * 4, MEMF_PUBLIC | MEMF_CLEAR);
	ahi_port = CreateMsgPort();
	if (ahi_port) ahi_io = (struct AHIRequest *)CreateIORequest(ahi_port, sizeof(struct AHIRequest));
	if (!ahi_buf || !ahi_io) goto fail;
	ahi_io->ahir_Version = 4;
#ifdef SOUNDMENU
	if (OpenDevice((STRPTR)AHINAME, AHI_NO_UNIT, (struct IORequest *)ahi_io, 0)) { Sys_AudioWhy = SYS_SND_NODEV; goto fail; }
#else
	if (OpenDevice((STRPTR)AHINAME, AHI_NO_UNIT, (struct IORequest *)ahi_io, 0)) goto fail;
#endif
	ahi_dev = 1;
	AHIBase = (struct Library *)ahi_io->ahir_Std.io_Device;
	ahi_hook.h_Entry = (ULONG (*)())ahi_sound;
	ahi_ctrl = AHI_AllocAudio(AHIA_AudioID, mode, AHIA_MixFreq, 48000, AHIA_Channels, 1, AHIA_Sounds, 1,
		AHIA_SoundFunc, (ULONG)&ahi_hook, TAG_DONE);
	if (!ahi_ctrl) goto fail;
	AHI_GetAudioAttrs(AHI_INVALID_ID, ahi_ctrl, AHIDB_MaxPlaySamples, (ULONG)&maxplay, TAG_DONE);
#ifdef SOUNDMENU
	if (!AHI_GetAudioAttrs(AHI_INVALID_ID, ahi_ctrl, AHIDB_Name, (ULONG)Sys_AudioAhiName, AHIDB_BufferLen, sizeof Sys_AudioAhiName, TAG_DONE))
		sprintf(Sys_AudioAhiName, "mode $%08lX", mode);
#endif
	si.ahisi_Type = AHIST_S16S;
	si.ahisi_Address = ahi_buf;
	si.ahisi_Length = AHI_SLOTS * ahi_n;
	if (AHI_LoadSound(0, AHIST_DYNAMICSAMPLE, &si, ahi_ctrl)) goto fail;
	if (AHI_ControlAudio(ahi_ctrl, AHIC_Play, TRUE, TAG_DONE)) goto fail;
	AHI_SetVol(0, 0x10000, 0x8000, ahi_ctrl, AHISF_IMM);
	AHI_SetFreq(0, ahi_rate, ahi_ctrl, AHISF_IMM);
	ahi_rd = ahi_wr = Sys_AudioCount = 0; ahi_run = 0;
	memset(&tone_hdmi, 0, sizeof tone_hdmi);
	ahi_on = 1; aud_open = 1;
#ifdef SOUNDMENU
	Sys_Log("audio: AHI mode %08lx (%s), %lu Hz, %d samples a block, max play %lu", mode, Sys_AudioAhiName, ahi_rate, ahi_n, maxplay);
#else
	Sys_Log("audio: AHI mode %08lx, %lu Hz, %d samples a block, max play %lu", mode, ahi_rate, ahi_n, maxplay);
#endif
	return 1;
fail:
#ifdef SOUNDMENU
	if (Sys_AudioWhy == SYS_SND_OK) Sys_AudioWhy = SYS_SND_MODE;
	Sys_Log("audio: AHI mode %08lx not available (%s), using Paula", mode, Sys_AudioWhy == SYS_SND_NODEV ? "no ahi.device" : "the mode didn't open");
#else
	Sys_Log("audio: AHI mode %08lx not available, using Paula", mode);
#endif
	Ahi_Close();
	return 0;
}

static void Ahi_Close(void)
{
	ahi_run = 0;
	if (ahi_ctrl) {
		AHI_ControlAudio(ahi_ctrl, AHIC_Play, FALSE, TAG_DONE);
		AHI_FreeAudio(ahi_ctrl);
		ahi_ctrl = NULL;
	}
	if (ahi_dev) { CloseDevice((struct IORequest *)ahi_io); ahi_dev = 0; }
	if (ahi_io) { DeleteIORequest((struct IORequest *)ahi_io); ahi_io = NULL; }
	if (ahi_port) { DeleteMsgPort(ahi_port); ahi_port = NULL; }
	if (ahi_buf) { FreeMem(ahi_buf, AHI_SLOTS * ahi_n * 4); ahi_buf = NULL; }
	ahi_on = 0; aud_open = 0;
}

static void Ahi_Queue(const unsigned short *s16, int samples)
{
	int slot, i, first = -1;
	WORD *d;
	if (samples > ahi_n) samples = ahi_n;
	Disable();
	if (Sys_AudioCount >= AHI_QMAX) {             /* full: drop the oldest waiting block */
		ahi_rd = (ahi_rd + 1) % AHI_SLOTS;
		Sys_AudioCount--;
		Sys_AudioDrops++;
	}
	slot = ahi_wr;
	Enable();
	d = ahi_buf + slot * ahi_n * 2;
	for (i = 0; i < samples; i++) {
		d[2 * i] = (WORD)audio_tone(&tone_hdmi, Sys_AudioTone, 0, audio_dc16(0, (long)s16[2 * i]));
		d[2 * i + 1] = (WORD)audio_tone(&tone_hdmi, Sys_AudioTone, 1, audio_dc16(1, (long)s16[2 * i + 1]));
	}
	for (; i < ahi_n; i++) {                      /* short block: hold the last level */
		d[2 * i] = i ? d[2 * i - 2] : 0;
		d[2 * i + 1] = i ? d[2 * i - 1] : 0;
	}
	Disable();
	ahi_wr = (ahi_wr + 1) % AHI_SLOTS;
	Sys_AudioCount++;
	if (!ahi_run && Sys_AudioCount >= AHI_START) {
		first = ahi_rd;
		ahi_rd = (ahi_rd + 1) % AHI_SLOTS;
		Sys_AudioCount--;
		ahi_run = 1;
	}
	Enable();
	if (first >= 0) AHI_SetSound(0, 0, first * ahi_n, ahi_n, ahi_ctrl, AHISF_IMM);
	Sys_Perf.aud_underruns = Sys_AudioUnderruns;
	Sys_Perf.aud_drops = Sys_AudioDrops;
}

static void Ahi_Pause(void)
{
#ifdef SOUNDMENU
	if (ahi_run) Sys_Log("audio: AHI paused: %lu sound starts in %lu frames, %lu underruns, %lu drops", (unsigned long)ahi_hooks,
		(unsigned long)ahi_frames, Sys_AudioUnderruns, Sys_AudioDrops);
#endif
	ahi_run = 0;
	AHI_SetSound(0, AHI_NOSOUND, 0, 0, ahi_ctrl, AHISF_IMM);
	Disable();
	ahi_rd = ahi_wr = Sys_AudioCount = 0;
	Enable();
}
#endif

/* sonic16 (3 Nov 2026): Sys_WaitFrame tells the sound how long a frame is while the frames are timed
 * to the HDMI refresh (0: not timed). AHI then plays a block in that time, so the queue stays where
 * it was (1-2 blocks) instead of sitting a block higher on the +0.2% step. Paula: see aud_len. */
void Sys_AudioLock(unsigned long frame_us)
{
#ifdef USE_AHI
	ahi_base = frame_us && ahi_on ? (ULONG)((unsigned long long)ahi_n * 1000000ULL / frame_us) : 0;
#endif
}

#ifdef SOUNDMENU
/* ---- the Sound menu (13 Dec 2026): at the end of the file, so the functions above keep their
 * PGO profile numbering ---- */
int Sys_AhiAllowed(void)
{
	return (SysBase->AttnFlags & ((1 << 3) | (1 << 7))) != 0;   /* AFB_68040, AFB_68060 */
}

/* AHIMODE=OFF | AUTO | $001A0000 | 0x001A0000 */
int Sys_ParseAhiMode(const char *v, int *out, unsigned long *id)
{
	const char *h = NULL;
	unsigned long x = 0;
	int n = 0;
	if (!v) return 0;
	if ((v[0] | 32) == 'o' && (v[1] | 32) == 'f' && (v[2] | 32) == 'f' && !v[3]) { *out = 0; return 1; }
	if ((v[0] | 32) == 'a' && (v[1] | 32) == 'u' && (v[2] | 32) == 't' && (v[3] | 32) == 'o' && !v[4]) { *out = 1; *id = 0; return 1; }
	if (v[0] == '$') h = v + 1;
	else if (v[0] == '0' && (v[1] | 32) == 'x') h = v + 2;
	if (!h) return 0;
	for (; *h; h++, n++) {
		int c = *h, d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
		if (d < 0 || n >= 8) return 0;
		x = (x << 4) | d;
	}
	if (!n) return 0;
	*out = 1; *id = x;
	return 1;
}

#ifdef USE_AHI
/* AHIBase for the requester and the names: ahi.device opened on its own (a game's open may be up too) */
static struct MsgPort *ahiq_port;
static struct AHIRequest *ahiq_io;
static struct Library *ahiq_saved;
static int ahiq_open(void)
{
	if (!Sys_AhiAllowed()) return 0;
	ahiq_port = CreateMsgPort();
	if (ahiq_port) ahiq_io = (struct AHIRequest *)CreateIORequest(ahiq_port, sizeof(struct AHIRequest));
	if (ahiq_io) {
		ahiq_io->ahir_Version = 4;
		if (!OpenDevice((STRPTR)AHINAME, AHI_NO_UNIT, (struct IORequest *)ahiq_io, 0)) {
			ahiq_saved = AHIBase;
			AHIBase = (struct Library *)ahiq_io->ahir_Std.io_Device;
			return 1;
		}
		DeleteIORequest((struct IORequest *)ahiq_io); ahiq_io = NULL;
	}
	if (ahiq_port) { DeleteMsgPort(ahiq_port); ahiq_port = NULL; }
	return 0;
}
static void ahiq_close(void)
{
	CloseDevice((struct IORequest *)ahiq_io);
	DeleteIORequest((struct IORequest *)ahiq_io); ahiq_io = NULL;
	DeleteMsgPort(ahiq_port); ahiq_port = NULL;
	AHIBase = ahiq_saved;   /* back to the game's open (NULL when none) */
}

int Sys_AhiModeName(unsigned long id, char *buf, int len)
{
	char tmp[48];
	int r;
	Sys_Log("ahi: looking up mode %08lx", id);
	if (!ahiq_open()) return -1;
	if (!buf) { buf = tmp; len = sizeof tmp; }
	buf[0] = 0;
	r = id != AHI_DEFAULT_ID && AHI_GetAudioAttrs(id, NULL, AHIDB_Name, (ULONG)buf, AHIDB_BufferLen, len, TAG_DONE) ? 1 : 0;
	ahiq_close();
	return r;
}

int Sys_AhiModePick(void *win, void *screen, unsigned long *id)
{
	struct AHIAudioModeRequester *req;
	struct Window *w = (struct Window *)win;
	struct Screen *sc = (struct Screen *)screen;
	int r = 0, rl = 0, rt = 0, rw = 318, rh = 198;
	if (!ahiq_open()) return -1;
	if (sc) {   /* 52 characters of the screen's font wide (the longest mode names, e.g. "Emu68 HDMI:HiFi 24 bit
	             * stereo 48 kHz (low latency)"; a third of the screen cut them, z00p 14 Dec 2026), half of the
	             * screen high (318 x 198 at least), centred on the menu window */
		int sw = sc->Width, sh = sc->Height, cx = sw / 2, cy = sh / 2;
		int fw = sc->RastPort.Font ? sc->RastPort.Font->tf_XSize : 8;
		if (52 * fw + 48 > rw) rw = 52 * fw + 48;
		if (sh / 2 > rh) rh = sh / 2;
		if (rw > sw) rw = sw;
		if (rh > sh) rh = sh;
		if (w) { cx = w->LeftEdge + w->Width / 2; cy = w->TopEdge + w->Height / 2; }
		rl = cx - rw / 2; rt = cy - rh / 2;
		if (rl + rw > sw) rl = sw - rw;
		if (rt + rh > sh) rt = sh - rh;
		if (rl < 0) rl = 0;
		if (rt < 0) rt = 0;
	}
	req = (struct AHIAudioModeRequester *)AHI_AllocAudioRequest(AHIR_Window, (ULONG)win, AHIR_SleepWindow, TRUE,
		sc ? AHIR_Screen : TAG_IGNORE, (ULONG)sc,
		AHIR_InitialLeftEdge, rl, AHIR_InitialTopEdge, rt, AHIR_InitialWidth, rw, AHIR_InitialHeight, rh,
		AHIR_TitleText, (ULONG)"Arnold: AHI Mode", AHIR_InitialAudioID, *id ? *id : AHI_DEFAULT_ID,
		AHIR_DoMixFreq, FALSE, AHIR_DoDefaultMode, TRUE, TAG_DONE);
	if (req) {
		if (AHI_AudioRequest(req, TAG_DONE)) { *id = req->ahiam_AudioID == AHI_DEFAULT_ID ? 0 : req->ahiam_AudioID; r = 1; }
		AHI_FreeAudioRequest(req);
	}
	ahiq_close();
	return r;
}

/* AHI Prefs' default mode: the Music unit's (255) ahiup_AudioMode in ENV:Sys/ahi.prefs (AHI_DEFAULT_ID
 * is for AHI_AllocAudio only); 0 when it can't be read */
static unsigned long ahi_prefs_mode(void)
{
	static UBYTE b[512];
	unsigned long mode = 0;
	LONG n = 0, i;
	BPTR f = Open((STRPTR)"ENV:Sys/ahi.prefs", MODE_OLDFILE);
	if (!f) return 0;
	n = Read(f, b, sizeof b);
	Close(f);
	if (n < 12 || memcmp(b, "FORM", 4)) return 0;
	for (i = 12; i + 8 <= n; ) {
		ULONG len = ((ULONG)b[i + 4] << 24) | ((ULONG)b[i + 5] << 16) | ((ULONG)b[i + 6] << 8) | b[i + 7];
		if (!memcmp(b + i, "AHIU", 4) && len >= 8 && i + 16 <= n && b[i + 8] == 255) {
			mode = ((ULONG)b[i + 12] << 24) | ((ULONG)b[i + 13] << 16) | ((ULONG)b[i + 14] << 8) | b[i + 15];
			break;
		}
		if (len > (ULONG)n) break;
		i += 8 + ((len + 1) & ~1UL);
	}
	return mode;
}

/* the mode (0: AHI Prefs' default) belongs to the Emu68 HDMI driver ("emu68hdmi", any case): only that
 * one needs the AGA picture on the PiStorm's HDMI to be heard. SND_DRVTEST (WinUAE tests): "uae". */
#ifdef SND_DRVTEST
#define AHI_HDMI_DRV "uae"
#else
#define AHI_HDMI_DRV "emu68hdmi"
#endif
int Sys_AhiIsHdmi(unsigned long id)
{
	char drv[32];
	const char *d = AHI_HDMI_DRV;
	int i;
	if (!Sys_AhiAllowed()) return 0;
	if (!id) id = ahi_prefs_mode();
	if (!id) return 0;
	if (!ahiq_open()) return 0;
	drv[0] = 0;
	i = AHI_GetAudioAttrs(id, NULL, AHIDB_BufferLen, sizeof drv, AHIDB_Driver, (ULONG)drv, TAG_DONE) ? 1 : 0;
	ahiq_close();
	drv[sizeof drv - 1] = 0;
	Sys_Log("ahi: mode %08lx driver '%s'", id, i ? drv : "?");
	if (!i) return 0;
	for (i = 0; d[i]; i++)
		if ((drv[i] | 32) != d[i]) return 0;
	return 1;
}

/* a frame's block for AHI: 1 when AHI has stopped calling SoundFunc */
static int ahi_stalled(void)
{
	if (!ahi_run) { ahi_hooks = ahi_seen = ahi_frames = ahi_quiet = 0; return 0; }
	ahi_frames++;
	if (ahi_hooks != ahi_seen) { ahi_seen = ahi_hooks; ahi_quiet = 0; return 0; }
	return ++ahi_quiet >= AHI_STALL;
}

/* AHI stopped during the game: Paula plays from here (the next Continue tries AHI again) */
static void ahi_fallback(void)
{
	Sys_AudioWhy = ahi_hooks * 4 < ahi_frames ? SYS_SND_SLOW : SYS_SND_STOPPED;
	Sys_Log("audio: AHI %s (%lu sound starts in %lu frames): Paula takes over",
		Sys_AudioWhy == SYS_SND_SLOW ? "too slow" : "stopped", (unsigned long)ahi_hooks, (unsigned long)ahi_frames);
	Ahi_Close();
	ahi_skip = 1;
	Sys_AudioOpen(aud_want_period, aud_want_samples, aud_want_int);
	ahi_skip = 0;
}
#else
int Sys_AhiModeName(unsigned long id, char *buf, int len) { (void)id; if (buf && len) buf[0] = 0; return -1; }
int Sys_AhiModePick(void *win, void *screen, unsigned long *id) { (void)win; (void)screen; (void)id; return -1; }
int Sys_AhiIsHdmi(unsigned long id) { (void)id; return 0; }
#endif
#endif
