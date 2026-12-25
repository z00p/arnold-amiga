/* Arnold host for AmigaOS: implements src/cpc/host.h on top of amiga_sys.c.
 * The core renders into an 8-bit chunky buffer (384 x 272, one byte per
 * pixel, PaletteRemap indices); amiga_sys converts it to AGA bitplanes.
 * Keyboard: Amiga rawkeys -> CPC key matrix, or the joystick (JOYKEYS, see joykey()). Joystick port 2 -> CPC joystick 0.
 * Sound: Paula, 8-bit stereo, 22.2 kHz, one block a frame (NOSOUND turns it off). */
#include "../cpc/host.h"
#include "../cpc/arnold.h"
#include "../cpc/cpc.h"
#include "../cpc/render.h"
#include "../cpc/asic.h"
#include "../cpc/snapshot.h"
#include "../cpc/diskimage/diskimg.h"
#include "../cpc/diskimage/dskwrite.h"
#include "../cpc/cassette.h"
#include "../cpc/tzx.h"
#include "amiga_sys.h"
#include "screenshot.h"
#include "keyscript.h"
#include "keymaplogic.h"
#include "gamedb.h"
#include "../cpc/savestate.h"
#include "tapeauto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

unsigned char *chunky;          /* W x H, one byte a pixel: 384 x 272 lores, 768 x 272 hires */
int W, H;
extern void Palette_Set(void);
BOOL Host_LoadFile(const char *n, unsigned char **pp, unsigned long *pl);   /* host_file.c (not in host.h) */

static GRAPHICS_BUFFER_INFO bi;
static GRAPHICS_BUFFER_COLOUR_FORMAT cf;
/* 444 samples a CPC frame (the core makes rate / 50.08), played at Paula
 * period 160: 444 x 160 = 71040 colour clocks, one PAL frame (71051). */
#define AUD_PERIOD 160
#define AUD_SAMPLES 444
static SOUND_PLAYBACK_FORMAT sf = {2, 16, 22240};
static struct SysMenu menu;
static int global_diskwrite = 1;      /* Write disks back: prefs diskwrite=, DISKWRITE=; a game's own prefs can turn it off */
static int global_fasttape = 1;       /* Fast tape: prefs fasttape=, FASTTAPE=; a game's own prefs can turn it off */
static int global_tapesound;   /* Tape sound (25 Oct 2026): prefs tapesound=, TAPESOUND=; per game too */
static int global_autotape = 1;   /* Auto-start tapes (1.5): prefs autotape=, AUTOTAPE=; per game too */
static int autotape_arg = -1;     /* AUTOTAPE= given (a key script run auto-starts only with AUTOTAPE=1) */
#ifndef NO_AUTODISK
static int global_autodisk = 1;   /* Auto-start disks (2.3): prefs autodisk=, AUTODISK=; per game too */
static int autodisk_arg = -1;     /* AUTODISK= given (a key script run auto-starts only with AUTODISK=1) */
#endif
static int global_scan;        /* RTG scanlines (1.2): prefs scanlines=, SCANLINES=; per game too */
/* Tapes (24 Oct 2026). The core plays a .cdt (cpc/tzxold.c) while the motor
 * runs: port B bit 7 follows the pulses, timed by the Z80's cycles. Fast tape:
 * while the motor runs and the tape has blocks left, frames are emulated but
 * not drawn (one in TAPE_SHOW is, so the loading screen and the border show
 * progress), there is no 50 Hz wait and Paula gets silence, so a tape that
 * takes minutes loads in seconds. The emulation itself is the same frame for
 * frame (only drawing and pacing change), so picky loaders still work. */
#define TAPE_SHOW 25
static char tape_in[SYS_PATH];        /* the tape the core has, by file name */
static int tape_mute;                 /* this frame's sound block is replaced by silence */
static unsigned long tape_fast_count, tape_fast_frames;
static int tape_fast_active(void)
{
	return menu.fasttape && tape_in[0] && CPC_GetTapeMotor() && TapeImage_IsPlayable();
}
/* Fast-forward (1.5, 28 Oct 2026): while the ` key (rawkey 0x00, top left, left
 * of 1) is held the emulation runs as fast as the machine allows: no 50 Hz wait,
 * a frame drawn only every FFWD_SHOW_US of real time, the sound not played (the
 * blocks still go through the DC filter, Sys_AudioSkip) and ">>" over the
 * picture. The CPC itself runs exactly as at real speed (only pacing, drawing and
 * sound output change). Releasing it restarts the 50 Hz schedule from now
 * (Sys_PacingRestart), so there is no catch-up burst, and the next sound block
 * starts Paula afresh (nothing queued during the fast stretch). */
#define RAW_FFWD 0x00
#define FFWD_SHOW_US 100000UL
static int ffwd_key, ffwd_on;
static unsigned long ffwd_drawn, ffwd_frames, ffwd_t0;
static int display_open, audio_open;
static int aud_period, aud_int;       /* how the open audio was set up (reopened when the timing changes) */
unsigned char hostpal[256][3];
static FILE *keylog;                  /* KEYLOG argument: raw key codes to PROGDIR:keys.log */
/* Test runs: KEYS=<script> drives the CPC keyboard by frame, SNAPDIR=<dir> takes
 * the SNAP dumps (<frame>.png) and a "done" file at QUIT. */
static int script_on;
static int turbo;                     /* TURBO argument: no 50 Hz wait, screen every 25th frame */
static unsigned long turbo_count;
static long script_frame;
static char snapdir[SYS_PATH] = "PROGDIR:snaps";
static int script_quit;
/* Frame skip (14 Oct 2026): when the emulation ends a frame behind the 50 Hz
 * schedule, the next frame is emulated but not drawn, so a slow machine keeps
 * the game and its sound at full speed and shows fewer frames. skip_max is the
 * most frames skipped in a row (SKIP=n, ToolType SKIP=n, prefs skip=n; 0 = off).
 * REFRESH=n (ToolType, prefs refresh=n) draws at most one frame in n, steadily,
 * like AmiMSX's Refresh setting; the adaptive skip works on top of it.
 * A frame a test script will SNAP is always drawn. The core asks about the
 * frame after next (it turns drawing on early, see arnold.c). */
static int gx_autostart;   /* frames until the GX4000 auto-start presses f2 (0 = off) */
static long help_after;    /* test: HELPAFTER=n presses Help once after n frames (0 = off) */
static long help_every;    /* test: HELPEVERY=n presses Help n frames after every start or Continue (RTG pilot menu cycles) */
static int skip_max = 3, skip_run, refresh = 1; static int rtglock = 1;   /* sonic16: Sys_PaceLock policy (RTGLOCK=n) */
extern int rtg_x_pan_forbid, rtg_x_pan_lines, rtg_x_pan_mirror, rtg_x_pan_flip, rtg_x_pan_lowpri, rtg_x_pan_testmiss, rtg_x_pan_backoff;   /* rtgfw.c (rtg17 tests): anchor pans under Forbid (PANFORBID=n), pan offset (PANLINES=n), page 1 mirrored (PANMIRROR=n) */
static int pan_lowpri_arg = -1;   /* PANLOWPRI=: -1 auto (on with Sys_PaceLock) */
static unsigned long refresh_count;
static long behind_us;
extern int (*CPC_SkipNextFrameHook)(void);

/* Performance figures for a scripted run, from frame PERF_SKIP (after the
 * cartridge has started) to QUIT. Times come from the Amiga's E-clock, so in
 * WinUAE they are emulated-machine time. "work" = emulation core + c2p (with
 * its chip RAM writes): what has to fit into the 20 ms of a PAL frame. */
#define PERF_SKIP 50
static unsigned long perf_t0, perf_t1, perf_snap_us;

/* Per-frame figures (vscroll, 20 Oct 2026; reassembler N4): for each measured
 * frame the work (wall time minus waits and snaps), the c2p time and the chip
 * longs written, so heavy moments (Sonic's springs) can be found by frame
 * number. Written to <snapdir>/frames.txt at the script's QUIT; the done file
 * gets the maximum and a histogram. */
#define FL_MAX 4000
static unsigned short fl_work[FL_MAX], fl_c2p[FL_MAX], fl_longs[FL_MAX]; static unsigned long fl_lines[FL_MAX], fl_vbf[FL_MAX], fl_beam[FL_MAX], fl_wsafe[FL_MAX], fl_ev[FL_MAX], fl_vb0[FL_MAX];   /* agaperf: lines, VBCounter at the flip, beam at show/flip, safe-buffer wait, events (1 vshift, 2 palette), VBCounter at Sys_ShowFrame */
static unsigned char fl_shown[FL_MAX];
static long fl_n;
static unsigned long fl_t, fl_wait, fl_c2pus, fl_lng, fl_snap, fl_frames; static unsigned long fl_lines0, fl_wsafe0, fl_vs0, fl_pal0;
static void framelog_tick(void)
{
	unsigned long t = Sys_Micros(), w, c, l;
	long i = script_frame - PERF_SKIP - 1;
	if (i >= 0 && i < FL_MAX) {
		w = (t - fl_t) - (Sys_Perf.wait_us - fl_wait) - (perf_snap_us - fl_snap);
		c = Sys_Perf.c2p_us - fl_c2pus; l = Sys_Perf.c2p_chip_longs - fl_lng;
		fl_work[i] = w > 65535 ? 65535 : w; fl_c2p[i] = c > 65535 ? 65535 : c; fl_longs[i] = l > 65535 ? 65535 : l;
		fl_shown[i] = Sys_Perf.c2p_frames != fl_frames;
		fl_n = i + 1; fl_lines[i] = Sys_Perf.c2p_lines - fl_lines0; fl_vbf[i] = Sys_Perf.flip_vb; fl_vb0[i] = Sys_Perf.show_vb; fl_beam[i] = (Sys_Perf.show_beam << 16) | Sys_Perf.flip_beam; fl_wsafe[i] = Sys_Perf.wait_safe_us - fl_wsafe0; fl_ev[i] = (Sys_Perf.vs_shifts + Sys_Perf.vs_recentres != fl_vs0) | ((Sys_Perf.palette_loads != fl_pal0) << 1);
	}
	fl_t = t; fl_wait = Sys_Perf.wait_us; fl_c2pus = Sys_Perf.c2p_us; fl_lng = Sys_Perf.c2p_chip_longs; fl_snap = perf_snap_us; fl_frames = Sys_Perf.c2p_frames; fl_lines0 = Sys_Perf.c2p_lines; fl_wsafe0 = Sys_Perf.wait_safe_us; fl_vs0 = Sys_Perf.vs_shifts + Sys_Perf.vs_recentres; fl_pal0 = Sys_Perf.palette_loads;
}
static void framelog_report(FILE *f)
{
	static const unsigned long edge[] = {16000, 18000, 20000, 22000, 25000, 30000, 40000};
	unsigned long h[8] = {0,0,0,0,0,0,0,0}, mw = 0, mc = 0, ml = 0, mwf = 0, rep = 0, repn = 0;
	long i; int k;
	char name[SYS_PATH + 16]; FILE *o;
	for (i = 0; i < fl_n; i++) {
		for (k = 0; k < 7 && fl_work[i] >= edge[k]; k++) ;
		h[k]++;
		if (fl_work[i] > mw) { mw = fl_work[i]; mwf = i; }
		if (fl_c2p[i] > mc) mc = fl_c2p[i];
		if (fl_longs[i] > ml) ml = fl_longs[i]; if (i && fl_shown[i] && fl_vbf[i] - fl_vbf[i - 1] > 1 && fl_vbf[i] - fl_vbf[i - 1] < 100) { rep += fl_vbf[i] - fl_vbf[i - 1] - 1; repn++; }
	}
	fprintf(f, "perf work_max_us=%lu at_frame=%ld c2p_max_us=%lu chip_bytes_max=%lu\n", mw, (long)mwf + PERF_SKIP + 1, mc, ml * 4); fprintf(f, "perf repeated_vblanks=%lu flips_after_a_gap=%lu\n", rep, repn);
	fprintf(f, "perf work_hist_ms <16:%lu 16-18:%lu 18-20:%lu 20-22:%lu 22-25:%lu 25-30:%lu 30-40:%lu >=40:%lu\n", h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7]);
	if (f == stdout) return;
	sprintf(name, "%s/frames.txt", snapdir);
	if (!(o = fopen(name, "w"))) return;
	fprintf(o, "frame work_us c2p_us chip_longs shown lines vb_flip vb_show beam_show beam_flip wait_safe_us ev\n");
	for (i = 0; i < fl_n; i++) fprintf(o, "%ld %u %u %u %u %lu %lu %lu %lu %lu %lu %lu\n", i + PERF_SKIP + 1, fl_work[i], fl_c2p[i], fl_longs[i], fl_shown[i], fl_lines[i], fl_vbf[i], fl_vb0[i], fl_beam[i] >> 16, fl_beam[i] & 0xffff, fl_wsafe[i], fl_ev[i]);
	fclose(o);
}

static void perf_report(FILE *f)
{
	long n = script_frame - 1 - PERF_SKIP;            /* frames measured */
	unsigned long total, c2p, wait, core, work, cf;
	if (n <= 0 || !perf_t0) return;
	total = perf_t1 - perf_t0;
	c2p = Sys_Perf.c2p_us; wait = Sys_Perf.wait_us;
	core = total - c2p - wait - Sys_Perf.pal_us - perf_snap_us;
	work = (core + c2p + Sys_Perf.pal_us) / n;         /* us of work per CPC frame */
	cf = Sys_Perf.c2p_frames ? Sys_Perf.c2p_frames : 1;
	fprintf(f, "perf frames=%ld wall_ms=%lu fps_x10=%lu\n", n, total / 1000, (unsigned long)n * 10000UL / (total / 1000 ? total / 1000 : 1));   /* 32-bit safe */
	fprintf(f, "perf core_us_per_frame=%lu c2p_us_per_shown_frame=%lu wait_us_per_frame=%lu\n",
		core / n, c2p / cf, wait / n);
	fprintf(f, "perf c2p_lines_per_shown_frame=%lu chip_bytes_per_shown_frame=%lu shown_frames=%lu\n",
		Sys_Perf.c2p_lines / cf, Sys_Perf.c2p_lines * Sys_Perf.line_bytes / cf, Sys_Perf.c2p_frames);
	fprintf(f, "perf work_us_per_frame=%lu budget_percent=%lu\n", work, work * 100 / 20000);
	fprintf(f, "perf wait_safe_us_per_frame=%lu wait_disp_us_per_frame=%lu wait_throttle_us_per_frame=%lu throttle_calls=%lu\n",
		Sys_Perf.wait_safe_us / n, Sys_Perf.wait_disp_us / n, Sys_Perf.wait_throttle_us / n, Sys_Perf.throttle_calls);
	fprintf(f, "perf late_frames=%lu palette_us_per_frame=%lu palette_loads=%lu\n", Sys_Perf.late_frames, Sys_Perf.pal_us / n, Sys_Perf.palette_loads);
	fprintf(f, "perf skipped_frames=%lu skip_max=%d refresh=%d shown_fps_x10=%lu\n", Sys_Perf.skipped_frames, skip_max, refresh, Sys_Perf.c2p_frames * 10000UL / (total / 1000 ? total / 1000 : 1));
	fprintf(f, "perf sound=%d audio_underruns=%lu audio_drops=%lu\n", audio_open, Sys_Perf.aud_underruns, Sys_Perf.aud_drops);
	if (Sys_Perf.lag_n) fprintf(f, "perf lag_avg_us=%lu lag_min_us=%lu lag_max_us=%lu lag_frames=%lu lag_over=%lu\n", Sys_Perf.lag_sum / Sys_Perf.lag_n, Sys_Perf.lag_min, Sys_Perf.lag_max, Sys_Perf.lag_n, Sys_Perf.lag_over);
	if (Sys_Perf.jr_frames) fprintf(f, "perf joyreread_reads=%lu joyreread_frames=%lu joyreread_after_start_avg_us=%lu joyreread_after_start_max_us=%lu joyreread_cost_avg_us=%lu joyreread_cost_max_us=%lu lowlevel_avg_us=%lu\n", Sys_Perf.jr_reads, Sys_Perf.jr_frames, Sys_Perf.jr_gain_sum / Sys_Perf.jr_frames, Sys_Perf.jr_gain_max, Sys_Perf.jr_cost_sum / Sys_Perf.jr_reads, Sys_Perf.jr_cost_max, Sys_Perf.jr_ll_n ? Sys_Perf.jr_ll_sum / Sys_Perf.jr_ll_n : 0);
	if (Sys_Perf.ls_n) fprintf(f, "perf latestart_frames=%lu latestart_avg_us=%lu latestart_max_us=%lu latestart_work_max_us=%lu latestart_holds=%lu\n", Sys_Perf.ls_n, Sys_Perf.ls_off_sum / Sys_Perf.ls_n, Sys_Perf.ls_off_max, Sys_Perf.ls_work_max, Sys_Perf.ls_holds);
#ifdef LATEDIAG
	{ extern uint32_t late_log[24][9]; extern int late_n; int i;
	  for (i = 0; i < late_n; i++) fprintf(f, "perf late %d: frame %lu behind %lu us, start offset %lu, last work %lu, anchors %lu, since anchor %lu us, since write %lu us, since mirror %lu us (mirror %lu us)\n", i,
		(unsigned long)late_log[i][0], (unsigned long)late_log[i][1], (unsigned long)late_log[i][2], (unsigned long)late_log[i][3], (unsigned long)late_log[i][4], (unsigned long)late_log[i][5], (unsigned long)late_log[i][6], (unsigned long)late_log[i][7], (unsigned long)late_log[i][8]); }
#endif
#ifndef NO_VSYNCCUT
	{ extern unsigned long CPC_VcutShifts; fprintf(f, "perf vsync_shifts=%lu\n", CPC_VcutShifts); }   /* lag18: frames that moved the phase */
#endif
	fprintf(f, "perf c2p_lines5=%lu c2p_lines6=%lu c2p_clear_planes=%lu chip_bytes_per_shown_frame_est=%lu\n", Sys_Perf.c2p_lines5, Sys_Perf.c2p_lines6, Sys_Perf.c2p_clear_planes,
		((Sys_Perf.c2p_lines - Sys_Perf.c2p_lines5 - Sys_Perf.c2p_lines6) * 8 + Sys_Perf.c2p_lines5 * 5 + Sys_Perf.c2p_lines6 * 6 + Sys_Perf.c2p_clear_planes) * (Sys_Perf.line_bytes / 8) / cf);
	if (Sys_Perf.bpu_sum) fprintf(f, "perf planes_shown_x10=%lu\n", Sys_Perf.bpu_sum * 10 / cf); if (Sys_Perf.c2p_chip_longs) fprintf(f, "perf chip_bytes_written_per_shown_frame=%lu\n", Sys_Perf.c2p_chip_longs * 4 / cf);
	fprintf(f, "perf vshift=%d vs_searches=%lu vs_shifts=%lu vs_recentres=%lu vs_us_per_shown_frame=%lu\n", Sys_VShiftOn_Last, Sys_Perf.vs_searches, Sys_Perf.vs_shifts, Sys_Perf.vs_recentres, Sys_Perf.vs_us / cf);
	if (Sys_Audit) fprintf(f, "perf audit_frames=%lu audit_bad_frames=%lu audit_bad_groups=%lu audit_copper_checks=%lu audit_copper_bad=%lu\n",
		Sys_Perf.audit_frames, Sys_Perf.audit_bad_frames, Sys_Perf.audit_bad_groups, Sys_Perf.audit_cop_checks, Sys_Perf.audit_cop_bad);
	framelog_report(f);
}

static void host_key(int code, int down, int qual);
static void script_setkey(int key, int down)
{
	if (key & KS_AMIGA) { host_key(key & 0x7f, down, 0); return; }   /* A:<key>: as if typed on the Amiga */
	if (down) CPC_SetKey(key); else CPC_ClearKey(key);
}

static void script_snap(void)
{
	char name[SYS_PATH + 32];
	extern unsigned char *chunky; extern int W, H; extern unsigned char hostpal[256][3];
	sprintf(name, "%s/%05ld.png", snapdir, script_frame);
	Screenshot_SavePNG(name, chunky, W, H, W, hostpal);
	if (Sys_RtgGrabOn && Sys_RtgActive) {   /* RTGGRAB: what the RTG screen really holds, beside the CPC frame */
		sprintf(name, "%s/rtg-%05ld.png", snapdir, script_frame);
		Sys_RtgGrab(name, chunky, W);
	}
}
static unsigned char audio_tmp[4096];
static unsigned long audio_tmp_len;

/* Amiga rawkey -> CPC key. UK Amiga layout; the CPC keys @ [ : ; ] sit where
 * the Amiga has [ ] ; ' #. -1 = no CPC key. Help is a host key. */
static const signed char rawmap[128] = {
/*00*/ CPC_KEY_HAT, CPC_KEY_1, CPC_KEY_2, CPC_KEY_3, CPC_KEY_4, CPC_KEY_5, CPC_KEY_6, CPC_KEY_7,
/*08*/ CPC_KEY_8, CPC_KEY_9, CPC_KEY_ZERO, CPC_KEY_MINUS, CPC_KEY_HAT, CPC_KEY_BACKSLASH, -1, CPC_KEY_F0,
/*10*/ CPC_KEY_Q, CPC_KEY_W, CPC_KEY_E, CPC_KEY_R, CPC_KEY_T, CPC_KEY_Y, CPC_KEY_U, CPC_KEY_I,
/*18*/ CPC_KEY_O, CPC_KEY_P, CPC_KEY_AT, CPC_KEY_OPEN_SQUARE_BRACKET, -1, CPC_KEY_F1, CPC_KEY_F2, CPC_KEY_F3,
/*20*/ CPC_KEY_A, CPC_KEY_S, CPC_KEY_D, CPC_KEY_F, CPC_KEY_G, CPC_KEY_H, CPC_KEY_J, CPC_KEY_K,
/*28*/ CPC_KEY_L, CPC_KEY_COLON, CPC_KEY_SEMICOLON, CPC_KEY_CLOSE_SQUARE_BRACKET, -1, CPC_KEY_F4, CPC_KEY_F5, CPC_KEY_F6,
/*30*/ -1, CPC_KEY_Z, CPC_KEY_X, CPC_KEY_C, CPC_KEY_V, CPC_KEY_B, CPC_KEY_N, CPC_KEY_M,
/*38*/ CPC_KEY_COMMA, CPC_KEY_DOT, CPC_KEY_FORWARD_SLASH, -1, CPC_KEY_FDOT, CPC_KEY_F7, CPC_KEY_F8, CPC_KEY_F9,
/*40*/ CPC_KEY_SPACE, CPC_KEY_DEL, CPC_KEY_TAB, CPC_KEY_SMALL_ENTER, CPC_KEY_RETURN, CPC_KEY_ESC, CPC_KEY_CLR, -1,
/*48*/ -1, -1, -1, -1, CPC_KEY_CURSOR_UP, CPC_KEY_CURSOR_DOWN, CPC_KEY_CURSOR_RIGHT, CPC_KEY_CURSOR_LEFT,
/*50*/ CPC_KEY_F1, CPC_KEY_F2, CPC_KEY_F3, CPC_KEY_F4, CPC_KEY_F5, CPC_KEY_F6, CPC_KEY_F7, CPC_KEY_F8,
/*58*/ CPC_KEY_F9, CPC_KEY_F0, -1, -1, -1, -1, -1, -1,
/*60*/ CPC_KEY_SHIFT, CPC_KEY_SHIFT, CPC_KEY_CAPS_LOCK, CPC_KEY_CONTROL, CPC_KEY_COPY, -1, -1, -1,   /* Right Alt: joystick fire 2, see joykey() */
/*68*/ -1, -1, -1, -1, -1, -1, -1, -1,
/*70*/ -1, -1, -1, -1, -1, -1, -1, -1,
/*78*/ -1, -1, -1, -1, -1, -1, -1, -1 };
#define RAW_HELP 0x5f

void Host_HandlePrinterOutput(void) {}

BOOL Host_SetDisplay(int Type, int Width, int Height, int Depth)
{
	if (!display_open) {
		W = Width; H = Height;
		/* a new buffer for each screen (lores/hires may differ): free the last
		 * one, or every Help / Continue or Power ON leaked 104 KB (208 KB hires).
		 * The core takes the pointer from Host_GetGraphicsBufferInfo each frame. */
		if (chunky) free(chunky);
		chunky = malloc(W * H);
		if (!chunky) return FALSE;
		memset(chunky, 0, W * H);
		if (!Sys_OpenDisplay(W, H, W > 400)) return FALSE;
		display_open = 1;
	}
	return TRUE;
}

GRAPHICS_BUFFER_COLOUR_FORMAT *Host_GetGraphicsBufferColourFormat(void)
{
	cf.BPP = 8;
	cf.Red.BPP = 3; cf.Red.Mask = 0xe0; cf.Red.Shift = 5;
	cf.Green.BPP = 3; cf.Green.Mask = 0x1c; cf.Green.Shift = 2;
	cf.Blue.BPP = 2; cf.Blue.Mask = 0x03; cf.Blue.Shift = 0;
	return &cf;
}

GRAPHICS_BUFFER_INFO *Host_GetGraphicsBufferInfo(void)
{
	bi.pSurface = chunky; bi.Width = W; bi.Height = H; bi.Pitch = W;
	return &bi;
}

BOOL Host_LockGraphicsBuffer(void) { return TRUE; }
void Host_UnlockGraphicsBuffer(void) {}

void Host_SwapGraphicsBuffers(void)
{
	/* Palette_Set() is commented out in render5.c's Render_DumpDisplay, so
	 * push the pens the core allocated this frame ourselves. */
	Palette_Set();
	/* TURBO (test runs): the core still renders every frame into chunky (SNAP
	 * dumps it), but only every 25th frame goes to the screen. */
	Sys_OsdSkip = skip_max;
	if (!turbo || (turbo_count++ % 25) == 0) Sys_ShowFrame(chunky, W);
}

void Host_SetPaletteEntry(int i, unsigned char r, unsigned char g, unsigned char b)
{
	/* Amiga colour 0 also fills the screen surround (everything outside the
	 * picture), so it shows the CPC's border colour, as a real monitor does
	 * out to the tube's edge: blue for BASIC, black for most Plus games
	 * (19 Oct 2026, z00p). The core's entry 0 itself is black (blanking). */
	/* Render_Black0Used (render5.c): black pens were on entry 0 during this
	 * frame, so colour 0 stays black for it (the border turned another colour
	 * part way down; the surround follows a frame later). */
	extern int Render_PaletteIndexBorder, Render_Black0Used;
	int bi = Render_Black0Used ? 0 : Render_PaletteIndexBorder;
	if (i >= 0 && i < 256) { hostpal[i][0] = r; hostpal[i][1] = g; hostpal[i][2] = b; }
	if (i == 0 && bi > 0 && bi < 256) { r = hostpal[bi][0]; g = hostpal[bi][1]; b = hostpal[bi][2]; }
	Sys_SetPaletteEntry(i, r, g, b);
	if (i == bi && bi > 0) Sys_SetPaletteEntry(0, r, g, b);
}

/* Screenshot: PROGDIR:Arnold-NNN.iff and .png, first free number. */
static void screenshot(void)
{
	char iff[64], png[64];
	int n;
	FILE *t;
	if (!chunky) return;
	for (n = 1; n < 1000; n++) {
		sprintf(iff, "PROGDIR:Arnold-%03d.iff", n);
		t = fopen(iff, "rb"); if (!t) break; fclose(t);
	}
	sprintf(png, "PROGDIR:Arnold-%03d.png", n);
	if (Screenshot_SaveILBM(iff, chunky, W, H, W, hostpal, W > 400) && Screenshot_SavePNG(png, chunky, W, H, W, hostpal))
		sprintf(menu.status, "Saved Arnold-%03d.iff and .png", n);
	else
		sprintf(menu.status, "Screenshot failed (Arnold-%03d)", n);
}

/* ---- sound: Paula via amiga_sys, one block a frame ---- */
void Host_WriteDataToSoundBuffer(unsigned char *p, unsigned long l) {}
BOOL Host_AudioPlaybackPossible(void) { return audio_open; }
SOUND_PLAYBACK_FORMAT *Host_GetSoundPlaybackFormat(void) { return &sf; }
BOOL Host_LockAudioBuffer(unsigned char **p1, unsigned long *l1, unsigned char **p2, unsigned long *l2, int size)
{
	if (!audio_open || size > (int)sizeof(audio_tmp)) return FALSE;
	*p1 = audio_tmp; *l1 = size; *p2 = NULL; *l2 = 0;
	audio_tmp_len = size;
	return TRUE;
}
void Host_UnLockAudioBuffer(void)
{
	if (tape_mute) memset(audio_tmp, 0, audio_tmp_len);   /* fast tape: silence (the queue drops what can't be played) */
	if (menu.tapesound) TapeAudio_Mix((unsigned short *)audio_tmp, audio_tmp_len / 4);   /* tape sound: the tape level into this block (cpc/cassette.c) */
	if (ffwd_on) { Sys_AudioSkip(audio_tmp, audio_tmp_len / 4); return; }   /* fast-forward: not played */
	Sys_AudioQueue(audio_tmp, audio_tmp_len / 4);
}

#ifndef NO_VSYNCCUT
/* lag18 (5 Nov 2026): frames end at the CPC's VSYNC (cpc/arnold.c); the sound stays on
 * the old 19968-cycle grid, so its blocks are exactly as before. vsynccut=0 in the
 * prefs or VSYNCCUT=0: the old fixed frame cut. */
extern void (*CPC_AudioFrameHook)(void);
static int vsynccut = 1;
static int vc_blocks;   /* sound grid points since the last frame end: 1, or 0 / 2 in the frame that moves the phase */
static void audio_frame(void) { vc_blocks++; if (audio_open) CPC_UpdateAudio(); }
#endif

/* Once a frame: the core mixes the frame's sound (Host_LockAudioBuffer /
 * Host_UnLockAudioBuffer queue it for Paula), then the 50 Hz wait. The Windows
 * host does the same; without the CPC_UpdateAudio call there is no sound. */
void Host_Throttle(void)
{
	int fast = tape_in[0] && tape_fast_active();
	if (fast != tape_mute) {   /* the log shows each fast stretch (only on changes) */
		static unsigned long t0;
		if (fast) { t0 = Sys_Micros(); Sys_Log("tape: fast on, block %d/%d", TapeImage_GetCurrentBlock() + 1, TapeImage_GetNumBlocks()); }
		else Sys_Log("tape: fast off after %lu frames in %lu ms", tape_fast_frames, (Sys_Micros() - t0) / 1000);
		tape_fast_frames = 0;
	}
	if (tape_mute && !fast) Sys_PacingRestart();   /* 1.5: no catch-up after fast tape either */
	tape_mute = fast;
	if (ffwd_key != ffwd_on) {   /* fast-forward starts or ends (only here, between two frames) */
		ffwd_on = ffwd_key;
		if (ffwd_on) {
			Sys_AudioPause();   /* silence now; nothing is queued until the key is let go */
			Sys_OsdHold(">>");
			ffwd_t0 = Sys_Micros(); ffwd_frames = 0; ffwd_drawn = ffwd_t0;
			Sys_Log("fast-forward: on");
		} else {
			Sys_OsdRelease(">>");
			Sys_PacingRestart();
			Sys_Log("fast-forward: off after %lu frames in %lu ms", ffwd_frames, (Sys_Micros() - ffwd_t0) / 1000);
		}
	}
	if (ffwd_on) fast = 1;
	{	/* tape sound: only at real speed */
		static int ts_was;
		static unsigned long ts_frames;
		if (menu.tapesound != ts_was) {
			ts_was = menu.tapesound;
			TapeAudio_Reset();
			Sys_Log("tape sound: %s", ts_was ? "on" : "off");
		}
		TapeAudio_On = menu.tapesound && audio_open && tape_in[0] && !fast;
		if (TapeAudio_On && !(++ts_frames % 500)) Sys_Log("tape sound: %lu frames mixed, %lu level changes", ts_frames, TapeAudio_Changes);
	}
#ifndef NO_VSYNCCUT
	if (audio_open && !CPC_AudioFrameHook) CPC_UpdateAudio();   /* VSYNC cut: audio_frame below */
#else
	if (audio_open) CPC_UpdateAudio();
#endif
#ifndef NO_VSYNCCUT
	if (CPC_AudioFrameHook) {   /* VSYNC cut: one 50 Hz wait per sound block, so the frame that moves the
	                               phase (0 or 2 blocks) keeps the sound queue and the pace in step */
		int n = vc_blocks;
		vc_blocks = 0;
		if (fast) { behind_us = 0; if (ffwd_on) ffwd_frames++; else tape_fast_frames++; return; }
		behind_us = 0;
		if (!turbo) while (n-- > 0) behind_us = Sys_WaitFrame();
		return;
	}
#endif
	if (fast) { behind_us = 0; if (ffwd_on) ffwd_frames++; else tape_fast_frames++; return; }   /* fast tape / fast-forward: no 50 Hz wait */
	behind_us = turbo ? 0 : Sys_WaitFrame();   /* TURBO: run flat out */
}

static int skip_hook(void)
{
	int fixed = refresh > 1 && (refresh_count++ % refresh) != 0;
	if (script_on && KeyScript_SnapAt(script_frame + 1)) { skip_run = 0; return 0; }
	if (ffwd_key) {   /* fast-forward: a frame now and then (about 10 a second of real time) */
		unsigned long t = Sys_Micros();
		skip_run = 0;
		if (t - ffwd_drawn < FFWD_SHOW_US) { Sys_Perf.skipped_frames++; return 1; }
		ffwd_drawn = t;
		return 0;
	}
	if (tape_in[0] && tape_fast_active()) { skip_run = 0; return (tape_fast_count++ % TAPE_SHOW) != 0; }
	tape_fast_count = 0;
	if (fixed) { Sys_Perf.skipped_frames++; return 1; }
	if (skip_max <= 0 || behind_us <= 0 || skip_run >= skip_max) { skip_run = 0; return 0; }
	skip_run++;
	Sys_Perf.skipped_frames++;
	return 1;
}
void Host_DoDriveLEDIndicator(int Drive, BOOL State) {}
void Host_SetDirectory(char *d) {}
unsigned long Host_GetCurrentTimeInMilliseconds(void) { return Sys_Millis(); }

static unsigned joy_prev; JOY2_FILE

/* Keyboard as joystick (16 Oct 2026). joykeys: 0 = off (the keyboard is the CPC
 * keyboard; Right Alt is fire 2; Space is only the CPC Space since 15 Dec 2026, NO_SPACEFIRE:
 * as 2.2, where Space also pressed fire 2 and the 6128 Plus firmware typed a Z for it in BASIC,
 * its key table turning the row 9 fire bits into Z / X), 1 = cursor keys
 * move, Z / Ctrl fire 1, X / Space fire 2, 2 = QAOP move, Space fire 1, M fire 2,
 * 3 (1.2) = cursors move, X / Space fire 1, Z / Ctrl fire 2 (mode 1's fire keys
 * swapped: R-Type reads fire 1 only, so charging the beam needs X).
 * In modes 1 to 3 those keys drive only the joystick. The keyboard's joystick
 * bits (kb_joy) are ORed with the real joystick every frame, so the pad and the
 * keys can be used together and releasing one never cancels the other; any
 * number of keys may be held at once. */
static int joykeys, global_joykeys;
static unsigned kb_joy;
static const struct { unsigned char mode, code; unsigned bit; } joykey_map[] = {
	{1, 0x4c, SYS_JOY_UP}, {1, 0x4d, SYS_JOY_DOWN}, {1, 0x4f, SYS_JOY_LEFT}, {1, 0x4e, SYS_JOY_RIGHT},
	{1, 0x31, SYS_JOY_FIRE1}, {1, 0x63, SYS_JOY_FIRE1}, {1, 0x32, SYS_JOY_FIRE2}, {1, 0x40, SYS_JOY_FIRE2},
	{2, 0x10, SYS_JOY_UP}, {2, 0x20, SYS_JOY_DOWN}, {2, 0x18, SYS_JOY_LEFT}, {2, 0x19, SYS_JOY_RIGHT},
	{2, 0x40, SYS_JOY_FIRE1}, {2, 0x37, SYS_JOY_FIRE2},
	{3, 0x4c, SYS_JOY_UP}, {3, 0x4d, SYS_JOY_DOWN}, {3, 0x4f, SYS_JOY_LEFT}, {3, 0x4e, SYS_JOY_RIGHT},
	{3, 0x32, SYS_JOY_FIRE1}, {3, 0x40, SYS_JOY_FIRE1}, {3, 0x31, SYS_JOY_FIRE2}, {3, 0x63, SYS_JOY_FIRE2},
#ifdef NO_SPACEFIRE
	{0, 0x40, SYS_JOY_FIRE2},
#endif
	{1, 0x65, SYS_JOY_FIRE2}, {2, 0x65, SYS_JOY_FIRE2}, {3, 0x65, SYS_JOY_FIRE2}, {0, 0x65, SYS_JOY_FIRE2},
};
/* returns 1 if the key belongs to the joystick only (no CPC key) */
static int joykey(int code, int down)
{
	int i, only = 0, hit = 0;
	for (i = 0; i < (int)(sizeof joykey_map / sizeof joykey_map[0]); i++)
		if (joykey_map[i].code == code && joykey_map[i].mode == joykeys) {
			if (down) kb_joy |= joykey_map[i].bit; else kb_joy &= ~joykey_map[i].bit;
			hit = 1;
		}
	if (hit && (joykeys != 0 || code == 0x65)) only = 1;   /* off: Right Alt is fire 2 only */
	return only;
}

/* Key remap (20 Oct 2026, z00p): Amiga key -> CPC key, from remap= in the prefs
 * or a game's .prefs, or REMAP= (ToolType or argument), e.g. "RSHIFT:M,RALT:SPACE".
 * The CPC has one Shift in its matrix, so this is how Right Shift can be a
 * different key (Pinball Dreams: right flipper = M). A remapped key gives only
 * its new key (it comes before the joy keys); no cost when nothing is remapped. */
static char remap_str[128], global_remap[128];
static short remap_key[128];
static int remap_on;
static int amiga_key_code(const char *s)
{
	int i, id;
	if ((i = KeyMap_AmigaNameCode(s)) >= 0) return i;
	if (!strcmp(s, "FFWD")) return RAW_FFWD;   /* key scripts: A:FFWD holds the fast-forward key (` ) */
	if (s[0] == 'F' && s[1] >= '1' && s[1] <= '9') { i = atoi(s + 1); if (i >= 1 && i <= 10) return 0x50 + i - 1; }
	if (strlen(s) == 1 && ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= '0' && s[0] <= '9'))) {
		id = KeyScript_KeyId(s);   /* a letter or digit: where the Amiga has that CPC key */
		for (i = 1; i < 0x40; i++) if (rawmap[i] == id) return i;
	}
	return -1;
}
/* rawkey -> name for the key map editor (names as remap= takes them); NULL if the key can't be remapped */
const char *Host_AmigaKeyName(int code, char *buf)
{
	const char *n = KeyMap_AmigaCodeName(code);
	int i;
	if (n) return n;
	if (code >= 0x50 && code <= 0x59) { sprintf(buf, "F%d", code - 0x50 + 1); return buf; }
	if (code >= 0 && code < 0x40 && rawmap[code] >= 0)
		for (i = 0; i < 36; i++) {
			buf[0] = (char)(i < 26 ? 'A' + i : '0' + i - 26); buf[1] = 0;
			if (KeyScript_KeyId(buf) == rawmap[code] && amiga_key_code(buf) == code) return buf;
		}
	return NULL;
}
static void remap_parse(const char *str)
{
	char buf[128], *p, *c;
	int i, a, k;
	for (i = 0; i < 128; i++) remap_key[i] = -1;
	remap_on = 0;
	strncpy(remap_str, str, sizeof remap_str - 1); remap_str[sizeof remap_str - 1] = 0;
	strcpy(buf, remap_str);
	for (p = buf; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32;
	for (p = strtok(buf, ", "); p; p = strtok(NULL, ", ")) {
		c = strchr(p, ':'); if (!c) continue; *c++ = 0;
		a = amiga_key_code(p); k = KeyScript_KeyId(c);
		/* the target must be a CPC key: "A:<name>" (a script's Amiga key) would be
		 * KS_AMIGA | rawkey, far past the CPC keyboard matrix in CPC_SetKey */
		if (a < 0 || k < 0 || (k & KS_AMIGA)) { Sys_Log("remap: can't map '%s:%s'", p, c); continue; }
		remap_key[a] = k; remap_on = 1;
	}
}

/* Save state hotkeys (1.4, 28 Oct 2026): Left Amiga + F1-F4 saves the state to slot
 * 1-4, Right Amiga + F1-F4 loads it. The emulation stops at the end of the frame
 * (Host_ProcessSystemEvents returns), main() saves or loads and runs on without
 * the menu. The Amiga keys are followed by their own key events too, so a key
 * script (A:LAMIGA, A:F1) can use them. */
#define QUAL_LCOMMAND 0x0040   /* IEQUALIFIER_LCOMMAND (devices/inputevent.h) */
#define QUAL_RCOMMAND 0x0080
static int hk_request;         /* 1-4: save to that slot, 0x100 + 1-4: load it */
static int amiga_held[2];      /* Left, Right Amiga down (from their key events) */
static void host_key(int code, int down, int qual)
{
	if (keylog) { fprintf(keylog, "%02x %s q=%04x\n", code, down ? "down" : "up", qual); fflush(keylog); }
	if (code == RAW_HELP) { if (down) Sys_RequestQuit(); return; }
	if (code >= 128) return;
	if (code == RAW_FFWD) { ffwd_key = down; return; }   /* fast-forward while held (never a CPC key) */
	if (code == 0x66 || code == 0x67) amiga_held[code - 0x66] = down;
	if (code >= 0x50 && code <= 0x53) {
		int l = (qual & QUAL_LCOMMAND) || amiga_held[0], r = (qual & QUAL_RCOMMAND) || amiga_held[1];
		if (l || r) { if (down) hk_request = (code - 0x50 + 1) | (l ? 0 : 0x100); HK_DOWN return; }   /* not for the CPC */
	}
	if (remap_on && remap_key[code] >= 0) { if (down) CPC_SetKey(remap_key[code]); else CPC_ClearKey(remap_key[code]); return; }
	if (joykey(code, down)) return;
	if (menu.running_model == SYS_MODEL_GX4000) return;   /* the console has no keyboard */
	if (code == 0x0d) {
		/* the Amiga's \ key: plain = the CPC's \, with Shift = the CPC's |
		 * (Shift+@), which RSX commands such as |CPM and Orion Prime's loader
		 * need (17 Oct 2026). Both cleared on release. */
		if (down) CPC_SetKey((qual & 3) ? CPC_KEY_AT : CPC_KEY_BACKSLASH);
		else { CPC_ClearKey(CPC_KEY_AT); CPC_ClearKey(CPC_KEY_BACKSLASH); }
		return;
	}
	if (rawmap[code] >= 0) {
		if (down) CPC_SetKey(rawmap[code]); else CPC_ClearKey(rawmap[code]);
	}
}

/* The stick (port 2, lowlevel's pads, keys as joystick) into CPC joystick 0's keys: only the
 * bits that changed, so a key script's own presses stay as they are. */
static void joy_apply(void)
{
	static const struct { unsigned bit; int key; } jk[] = {
		{SYS_JOY_UP, CPC_KEY_JOY_UP}, {SYS_JOY_DOWN, CPC_KEY_JOY_DOWN},
		{SYS_JOY_LEFT, CPC_KEY_JOY_LEFT}, {SYS_JOY_RIGHT, CPC_KEY_JOY_RIGHT},
		{SYS_JOY_FIRE1, CPC_KEY_JOY_FIRE1}, {SYS_JOY_FIRE2, CPC_KEY_JOY_FIRE2} };
	unsigned joy = Sys_ReadJoystick() | kb_joy, diff = joy ^ joy_prev;
	int i;
#ifdef KEYLOG_LL   /* test builds: also lowlevel ports 2-3 and the keyboard joystick */
	if (keylog && diff) { fprintf(keylog, "joy %02x raw %08lx ll2 %08lx ll3 %08lx kb %02x\n", joy, Sys_JoyRaw(1), Sys_JoyRaw(2), Sys_JoyRaw(3), kb_joy); fflush(keylog); }
#else
	if (keylog && diff) { fprintf(keylog, "joy %02x raw %08lx\n", joy, Sys_JoyRaw(1)); fflush(keylog); }
#endif
	for (i = 0; i < 6; i++)
		if (diff & jk[i].bit) { if (joy & jk[i].bit) CPC_SetKey(jk[i].key); else CPC_ClearKey(jk[i].key); }
	joy_prev = joy;
#ifndef NO_PAD2
	{   /* Pad 2 (30 Nov 2026): Amiga port 1 into the CPC's joystick 2, the core's CPC_JOY1_* keys (row 6:
		 * 6 5 R T G F, wired to the same matrix lines as those keys on a real CPC); only the bits that
		 * changed, as above */
		static const int jk2[6] = { CPC_JOY1_UP, CPC_JOY1_DOWN, CPC_JOY1_LEFT, CPC_JOY1_RIGHT, CPC_JOY1_FIRE1, CPC_JOY1_FIRE2 };
		JOY2_BLOCK
		unsigned j2 = Sys_Pad2Bits, d2 = j2 ^ joy2_prev;
		if (d2) {
			if (keylog) { fprintf(keylog, "joy2 %02x raw %08lx\n", j2, Sys_JoyRaw(0)); fflush(keylog); }
			for (i = 0; i < 6; i++)
				if (d2 & jk[i].bit) { if (j2 & jk[i].bit) CPC_SetKey(jk2[i]); else CPC_ClearKey(jk2[i]); }
			joy2_prev = j2;
		}
	}
#endif
}

#ifndef NO_JOYREREAD
/* 1.8 (8 Nov 2026): the stick is read again when the game reads it (the core's CPC_JoyReadHook at
 * keyboard row 9), not only at the frame start, so the game sees it as it is at its own read, as
 * on a real CPC. A frame is emulated in less than a display period, so the read comes that much
 * later in real time: up to the frame's whole work time. At most JR_MAX reads a frame and JR_GAP
 * CPC cycles apart (about 2 ms of CPC time), so a game polling the row in a loop costs nothing
 * more; a CD32 read takes about 0.5 ms with interrupts off. JOYREREAD=0 or joyreread=0 in the
 * prefs: once a frame, as 1.7. */
extern void (*CPC_JoyReadHook)(void);
static int joyreread = 1;
#define JR_GAP 2000
#ifndef NO_KTRLONCE
#define JR_LOGTXT "read again at the game's read (up to 4 a frame; KTRL CD32+ once a frame)"
#else
#define JR_LOGTXT "read again at the game's read (up to 4 a frame)"
#endif
#define JR_MAX 4
static unsigned long jr_last;
static int jr_n;
static void joy_reread(void)
{
	unsigned long n = CPC_GetNopCount();
	if (jr_n >= JR_MAX || n - jr_last < JR_GAP) return;
#ifndef NO_KTRLONCE
	/* 2.1.1: the low clock (KTRL CD32+) is read once a frame, as CD32 games read a pad: a Mega Multi
	 * adapter on it misread fire 2 with reads in between (z00p's A1200, 21 Nov 2026) */
	if (Sys_PadType == 2) return;
#endif
	jr_last = n; jr_n++;
	Sys_LagReread();
	{ unsigned long t0 = Sys_Micros(), t;
	  Sys_JoyPortOnly = 1; joy_apply(); Sys_JoyPortOnly = 0;   /* not the USB pads: 0.4 ms (amiga_joy.c) */
	  t = Sys_Micros() - t0; Sys_Perf.jr_cost_sum += t; if (t > Sys_Perf.jr_cost_max) Sys_Perf.jr_cost_max = t; }
}
#endif

BOOL Host_ProcessSystemEvents(void)
{
	int code, down, qual;

	if (script_on) {
		int fl = KeyScript_Frame(script_frame, script_setkey);
		if (script_frame == PERF_SKIP) { perf_t0 = Sys_Micros(); memset(&Sys_Perf, 0, sizeof Sys_Perf); perf_snap_us = 0; fl_n = 0; }
		if (script_frame >= PERF_SKIP) framelog_tick();
		if (fl & KS_SNAP) { unsigned long t = Sys_Micros(); script_snap(); perf_snap_us += Sys_Micros() - t; }
		if (fl & KS_QUIT) { script_quit = 1; perf_t1 = Sys_Micros(); Sys_RequestQuit(); }
		script_frame++;
	}
	{ static long hb; if (++hb % 50 == 0) Sys_Heartbeat(hb, behind_us); }
	/* GX4000 with the Plus system cartridge (19 Oct 2026, z00p): that cartridge
	 * shows the f1 BASIC / f2 Burnin' Rubber menu (the console came with a
	 * game-only cartridge instead), and a console has no keyboard: press f2
	 * for it, held for a few frames once the menu is up */
	if (gx_autostart > 0) {
		gx_autostart--;
		if (gx_autostart == 6) CPC_SetKey(CPC_KEY_F2);
		if (gx_autostart == 0) CPC_ClearKey(CPC_KEY_F2);
	}
	TapeAuto_Frame(script_setkey);   /* auto-start tapes: the load command, key by key (1.5) */
	if (help_after > 0 && --help_after == 0) { Sys_RequestQuit(); help_after = help_every; }
	if (Sys_Poll()) return TRUE;
	while (Sys_GetKey(&code, &down, &qual)) host_key(code, down, qual);
	Sys_LagSample();   /* lag18: the stick is sampled for the next frame now */
	joy_apply();
#ifndef NO_JOYREREAD
	jr_n = 0; jr_last = CPC_GetNopCount();   /* 1.8: and again at the game's own read (joy_reread) */
#endif
	return Sys_Poll() || hk_request;
}

/* Argument keywords ignore case, as AmigaDOS does (13 Oct 2026: "Arnold bench"
 * typed in lower case started the emulator instead). Return 0 on a match. */
static int kwncmp(const char *a, const char *kw, int n)
{
	while (n-- > 0) {
		char x = *a++, y = *kw++;
		if (x >= 'a' && x <= 'z') x -= 32;
		if (x != y) return 1;
		if (!x) return 0;
	}
	return 0;
}
static int kwcmp(const char *a, const char *kw) { return kwncmp(a, kw, (int)strlen(kw) + 1); }

static int has_ext(const char *n, const char *ext)
{
	int ln = strlen(n), le = strlen(ext);
	if (ln < le) return 0;
	n += ln - le;
	while (*ext) { char a = *n++, b = *ext++; if (a >= 'A' && a <= 'Z') a += 32; if (a != b) return 0; }
	return 1;
}

/* Arnold [file ...] [NOSOUND] [HIRES] [TALL] [WIDE] [MENU] [P=prefs] [SKIP=n] [REFRESH=n] [JOYKEYS=0|1|2]
 * [PAD=0|CD32] [SPEED=50|DISPLAY] [VIDEO=AUTO|PAL|NTSC] [MODEL=464|664|6128|PLUS|GX4000] [DISKWRITE=0|1]: .cpr cartridge (default
 * PROGDIR:roms/system.cpr), .dsk disk in drive A (a second one in B), .sna
 * snapshot. Starts straight into the emulation unless MENU is given or
 * nothing could be loaded. Help brings up the menu; Continue resumes. */
static unsigned char *cart_data;      /* kept: the core may refer to it */

/* Prefs: a text file of key=value lines. PREFS=<file> ToolType or P=<file>
 * argument names it; default PROGDIR:Arnold.prefs. Save Prefs writes it. */
#ifndef NO_LUPA
static int prefs_rtg_seen;            /* Lupa: the prefs file set rtg= (it comes before ENV:AmiEmu/Display) */
#endif
#ifdef SOUNDMENU
static int prefs_snd_seen;            /* the prefs file set soundout= (1) / ahimode= (2) */
static unsigned long prefs_ahimode;   /* its AHI mode: AHIMODE= with a mode that is gone falls back to it */
static int snd_report;                /* a game ran: the next menu says what the sound played on */
static void sound_start(const char *word);
static void sound_report(void);
#endif
static void prefs_load(void)
{
	FILE *f = fopen(menu.prefs, "r");
	char line[SYS_PATH + 16], *v;
	if (!f) return;
	while (fgets(line, sizeof line, f)) {
		line[strcspn(line, "\r\n")] = 0;
		v = strchr(line, '='); if (!v) continue; *v++ = 0;
		if (!strcmp(line, "sound")) menu.sound = atoi(v);
		else if (!strcmp(line, "hires")) menu.hires = atoi(v);
		else if (!strcmp(line, "tall")) menu.tall = atoi(v);
		else if (!strcmp(line, "wide")) menu.wide = atoi(v);
		else if (!strcmp(line, "skip")) skip_max = atoi(v);
		else if (!strcmp(line, "refresh")) refresh = atoi(v);
		else if (!strcmp(line, "joykeys")) joykeys = atoi(v);
		else if (!strcmp(line, "remap")) remap_parse(v);
#ifndef NO_CD32KIT
		else if (!strcmp(line, "pad")) Sys_PadType = atoi(v) == 1 ? 1 : atoi(v) == 2 ? 2 : 0;   /* 2: KTRL CD32+ (2.0) */
#else
		else if (!strcmp(line, "pad")) Sys_PadType = atoi(v) == 1;
#endif
#ifndef NO_PAD2
		else if (!strcmp(line, "pad2")) { int k = Sys_ParsePad2(v); Sys_Pad2Type = k >= 0 ? k : SYS_PAD2_NONE; }   /* Pad 2: Amiga port 1 */
#endif
		else if (!strcmp(line, "speed")) { int k = Sys_ParseSpeed(v); if (k >= 0) menu.speed = k; }
		else if (!strcmp(line, "video")) { int k = Sys_ParseVideo(v); if (k >= 0) menu.video = k; }
		else if (!strcmp(line, "model")) { int k = Sys_ParseModel(v); if (k >= 0) menu.model = k; }
		else if (!strcmp(line, "cart") && v[0]) strncpy(menu.cart, v, SYS_PATH - 1);
		else if (!strcmp(line, "diska")) strncpy(menu.diska, v, SYS_PATH - 1);
		else if (!strcmp(line, "diskb")) strncpy(menu.diskb, v, SYS_PATH - 1);
		else if (!strcmp(line, "diskwrite")) menu.diskwrite = atoi(v) ? 1 : 0;
		else if (!strcmp(line, "fasttape")) menu.fasttape = atoi(v) ? 1 : 0;
		else if (!strcmp(line, "tapesound")) menu.tapesound = atoi(v) ? 1 : 0;
		else if (!strcmp(line, "autotape")) menu.autotape = atoi(v) ? 1 : 0;
#ifndef NO_AUTODISK
		else if (!strcmp(line, "autodisk")) menu.autodisk = atoi(v) ? 1 : 0;
#endif
#ifndef NO_LUPA
		else if (!strcmp(line, "rtg")) { menu.rtg = atoi(v) ? 1 : 0; prefs_rtg_seen = 1; }
#else
		else if (!strcmp(line, "rtg")) menu.rtg = atoi(v) ? 1 : 0;
#endif
		else if (!strcmp(line, "hdmisound")) menu.hdmisound = atoi(v) ? 1 : 0;
#ifdef SOUNDMENU
		else if (!strcmp(line, "soundout")) { menu.ahiout = !kwcmp(v, "AHI") || atoi(v) == 1; prefs_snd_seen |= 1; }   /* paula | ahi */
		else if (!strcmp(line, "ahimode")) { int o; unsigned long id = 0; if (Sys_ParseAhiMode(v, &o, &id) && o) { menu.ahimode = id; prefs_snd_seen |= 2; } }   /* auto | $id */
#endif
#ifndef NO_USBPADS
		else if (!strcmp(line, "usbpads")) menu.usbpads = atoi(v) ? 1 : 0;
#endif
		else if (!strcmp(line, "tone")) { int k = Sys_ParseTone(v); if (k >= 0) menu.tone = k; }
		else if (!strcmp(line, "rtglock")) rtglock = atoi(v);   /* sonic16 test setting, as RTGLOCK=n */
		else if (!strcmp(line, "lsmargin")) Sys_LateMarginUs = atol(v);   /* lag18 test setting, as LSMARGIN=us (0: no late start) */
#ifndef NO_VSYNCCUT
		else if (!strcmp(line, "vsynccut")) vsynccut = atoi(v) ? 1 : 0;   /* lag18 test setting, as VSYNCCUT=0/1 */
#ifndef NO_JOYREREAD
		else if (!strcmp(line, "joyreread")) joyreread = atoi(v) ? 1 : 0;   /* 1.8, as JOYREREAD=0/1 */
#endif
#endif
		else if (!strcmp(line, "scanlines")) { int k = Sys_ParseScan(v); if (k >= 0) menu.scan = k; }
#ifndef NO_RTGMODE
		else if (!strcmp(line, "rtgmode"))   /* the RTG play mode (issue #2): auto, or a ModeID in hex ($ or 0x) */
			Sys_RtgModePref = (v[0] == '$') ? strtoul(v + 1, NULL, 16) : (v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) ? strtoul(v + 2, NULL, 16) : 0;
#endif
		else if (!strcmp(line, "tape")) strncpy(menu.tape, v, SYS_PATH - 1);
#ifndef NO_MEDIADIRS
		else if (!strcmp(line, "cartdir")) Sys_SetMediaDir(0, v);   /* 2.3: where the requesters open first (CARTDIR= etc.) */
		else if (!strcmp(line, "diskdir")) Sys_SetMediaDir(1, v);
		else if (!strcmp(line, "tapedir")) Sys_SetMediaDir(2, v);
#endif
	}
	fclose(f);
#ifdef SOUNDMENU
	/* a prefs file of 2.2 or before: Paula, or with hdmisound=1 AHI in the HDMI mode */
	if (!(prefs_snd_seen & 1) && menu.hdmisound > 0) { menu.ahiout = 1; if (!(prefs_snd_seen & 2)) menu.ahimode = SYS_AHI_HDMI; }
	menu.hdmisound = -1;              /* from here: the HDMISOUND word / ToolType, if given */
	prefs_ahimode = menu.ahimode;
#endif
}

#ifndef NO_SAFEFILES
/* Amiga port (24 Dec 2026): a settings file is written beside the old one and takes its place only when
 * it is all there; a full disk used to leave it empty. The temp name is short, so it stays itself on a
 * volume that cuts names to 30 characters; there "<long game name>.prefs" can be the game's own file
 * (Host_NameKept, amiga_wb.c), which must not be written over. */
#define TMP_NAME "Arnold.tmp"
static void beside(const char *name, char *out)   /* TMP_NAME in name's drawer; out: SYS_PATH + 40 */
{
	const char *p, *f = name;
	for (p = name; *p; p++) if (*p == '/' || *p == ':') f = p + 1;
	sprintf(out, "%.*s%s", (int)(f - name), name, TMP_NAME);
}
static int swap_in(const char *tmp, const char *name)   /* the finished tmp becomes name */
{
	FILE *f = fopen(name, "rb");
	if (f) {
		fclose(f);
		if (!Host_FileWritable(name)) { remove(tmp); return 0; }   /* protected: stays as it is */
		remove(name);
	}
	return rename(tmp, name) == 0;
}
static FILE *settings_open(const char *name, char *tmp)
{
	if (!Host_NameKept(name)) return NULL;
	beside(name, tmp);
	return fopen(tmp, "w");
}
static int settings_close(FILE *f, const char *tmp, const char *name)
{
	int ok = !ferror(f);
	if (fclose(f)) ok = 0;
	if (ok) return swap_in(tmp, name);
	remove(tmp);
	return 0;
}
#endif

static void prefs_save(void)
{
#ifndef NO_SAFEFILES
	char tmp[SYS_PATH + 40];
	FILE *f = settings_open(menu.prefs, tmp);
#else
	FILE *f = fopen(menu.prefs, "w");
#endif
	char msg[SYS_PATH + 32];
	if (!f) { sprintf(msg, "Can't write prefs\n%s", menu.prefs); Sys_MenuError(msg); return; }
	fprintf(f, "; Arnold prefs\nsound=%d\nhires=%d\nskip=%d\nrefresh=%d\njoykeys=%d\npad=%d\nspeed=%s\nvideo=%s\nmodel=%s\ncart=%s\ndiska=%s\ndiskb=%s\n",
		menu.sound, menu.hires, skip_max, refresh, global_joykeys, Sys_PadType,
		Sys_SpeedNames[menu.speed ? 1 : 0], Sys_VideoNames[menu.video >= 0 && menu.video <= 2 ? menu.video : 0],
		Sys_ModelNames[menu.model >= 0 && menu.model < SYS_MODELS ? menu.model : SYS_MODEL_PLUS], menu.cart, menu.diska, menu.diskb);
	fprintf(f, "tall=%d\nwide=%d\n", menu.tall, menu.wide);
	fprintf(f, "rtg=%d\n", menu.rtg);
	fprintf(f, "diskwrite=%d\n", global_diskwrite);
	fprintf(f, "fasttape=%d\ntape=%s\n", global_fasttape, menu.tape);
	fprintf(f, "tapesound=%d\n", global_tapesound);
	fprintf(f, "autotape=%d\n", global_autotape);
#ifndef NO_AUTODISK
	fprintf(f, "autodisk=%d\n", global_autodisk);
#endif
#ifdef SOUNDMENU
	fprintf(f, "hdmisound=%d\n", menu.ahiout && menu.ahimode == SYS_AHI_HDMI ? 1 : 0);   /* what 2.2 reads */
	fprintf(f, "soundout=%s\n", menu.ahiout ? "ahi" : "paula");
	if (menu.ahimode) fprintf(f, "ahimode=$%08lX\n", menu.ahimode); else fprintf(f, "ahimode=auto\n");
#else
	fprintf(f, "hdmisound=%d\n", menu.hdmisound);
#endif
#ifndef NO_USBPADS
	fprintf(f, "usbpads=%d\n", menu.usbpads);
#endif
#ifndef NO_PAD2
	fprintf(f, "pad2=%d\n", Sys_Pad2Type);
#endif
	fprintf(f, "tone=%s\n", Sys_ToneWords[menu.tone >= 0 && menu.tone <= 2 ? menu.tone : 1]);
	if (rtglock != 1) fprintf(f, "rtglock=%d\n", rtglock);
	if (Sys_LateMarginUs != 4000) fprintf(f, "lsmargin=%ld\n", Sys_LateMarginUs);
#ifndef NO_VSYNCCUT
	if (!vsynccut) fprintf(f, "vsynccut=0\n");
#ifndef NO_JOYREREAD
	if (!joyreread) fprintf(f, "joyreread=0\n");
#endif
#endif
	fprintf(f, "scanlines=%s\n", Sys_ScanWords[global_scan > 0 && global_scan < SYS_SCANS ? global_scan : 0]);
#ifndef NO_RTGMODE
	if (Sys_RtgModePref) fprintf(f, "rtgmode=$%08lX\n", Sys_RtgModePref); else fprintf(f, "rtgmode=auto\n");
#endif
	if (global_remap[0]) fprintf(f, "remap=%s\n", global_remap);
#ifndef NO_MEDIADIRS
	if (Sys_MediaDir[0][0]) fprintf(f, "cartdir=%s\n", Sys_MediaDir[0]);   /* only when set (default: PROGDIR:carts etc.) */
	if (Sys_MediaDir[1][0]) fprintf(f, "diskdir=%s\n", Sys_MediaDir[1]);
	if (Sys_MediaDir[2][0]) fprintf(f, "tapedir=%s\n", Sys_MediaDir[2]);
#endif
#ifndef NO_SAFEFILES
	if (!settings_close(f, tmp, menu.prefs)) { sprintf(msg, "Can't write prefs (disk full?)\n%s", menu.prefs); Sys_MenuError(msg); }
#else
	fclose(f);
#endif
}

/* Per-game settings: <cartridge>.prefs beside the file (sound, hires, joy keys,
 * full height, key remap), applied when that game is powered on; the global
 * prefs come back otherwise. A disk game (the Plus with the system cartridge,
 * or a plain CPC, with a disk in drive A) uses <disk A>.prefs (20 Oct 2026). */
static int global_sound, global_hires, global_tall, global_wide, global_rtg;   /* menu.game_prefs: 0 none, 1 <game>.prefs, 2 Games.db */
/* the file a game is known by: its cartridge, or for a disk game (the Plus with the
 * system cartridge, or a plain CPC) disk A, or for a tape game the tape */
static const char *game_media(void)
{
	const char *c = menu.cart, *e = c + strlen(c);
	int plus = menu.model == SYS_MODEL_PLUS || menu.model == SYS_MODEL_GX4000;
	int system = e - c >= 10 && !kwcmp(e - 10, "SYSTEM.CPR");
	/* a tape game (24 Oct 2026): <tape>.prefs when there is a tape and no disk
	 * in drive A (or a 464, which has no drive) */
	if (menu.tape[0] && (!plus || system) && (!menu.diska[0] || menu.model == SYS_MODEL_464)) return menu.tape;
	return menu.diska[0] && (!plus || system) ? menu.diska : menu.cart;
}
static void game_prefs_name(char *out)
{
	sprintf(out, "%s.prefs", game_media());
}

/* one settings line of a game's .prefs or of its Games.db block */
static void game_setting(const char *key, const char *v)
{
	if (!strcmp(key, "sound")) menu.sound = atoi(v);
	else if (!strcmp(key, "hires")) menu.hires = atoi(v);
	else if (!strcmp(key, "joykeys")) joykeys = atoi(v);
	else if (!strcmp(key, "tall")) menu.tall = atoi(v);
	else if (!strcmp(key, "wide")) menu.wide = atoi(v);
	else if (!strcmp(key, "rtg")) menu.rtg = atoi(v) ? 1 : 0;
	else if (!strcmp(key, "scanlines")) { int k = Sys_ParseScan(v); if (k >= 0) menu.scan = k; }
	else if (!strcmp(key, "remap")) remap_parse(v);
	else if (!strcmp(key, "diskwrite")) menu.diskwrite = atoi(v) ? 1 : 0;
	else if (!strcmp(key, "fasttape")) menu.fasttape = atoi(v) ? 1 : 0;
	else if (!strcmp(key, "tapesound")) menu.tapesound = atoi(v) ? 1 : 0;
	else if (!strcmp(key, "autotape")) menu.autotape = atoi(v) ? 1 : 0;
#ifndef NO_AUTODISK
	else if (!strcmp(key, "autodisk")) menu.autodisk = atoi(v) ? 1 : 0;
#endif
}
static void db_setting(const char *key, const char *v, void *u) { (void)u; game_setting(key, v); }

/* Game settings (1.2): <game>.prefs, else the PROGDIR:Games.db block with the CRC-32 of
 * the image (gamedb.c; a disk's original, see GameDB_Settings). Save for game always
 * wins. menu.game_prefs: 1 = .prefs ("+game"), 2 = Games.db ("+db"). */
#define GAMES_DB "PROGDIR:Games.db"
static void game_prefs_apply(void)
{
	char name[SYS_PATH + 8], title[64];
	menu.sound = global_sound; menu.hires = global_hires; menu.game_prefs = 0; menu.tall = global_tall; menu.wide = global_wide; menu.rtg = global_rtg;
	menu.diskwrite = global_diskwrite;
	menu.fasttape = global_fasttape; menu.tapesound = global_tapesound; menu.scan = global_scan; menu.autotape = global_autotape;
#ifndef NO_AUTODISK
	menu.autodisk = global_autodisk;
#endif
	joykeys = global_joykeys;
	if (strcmp(remap_str, global_remap)) remap_parse(global_remap);
	game_prefs_name(name);
	menu.game_prefs = GameDB_Settings(name, menu.diska, GAMES_DB, db_setting, NULL, title, sizeof title);
	if (menu.game_prefs == GDB_DB) Sys_Log("Games.db: '%s' (CRC %08lX) for %s", title, GameDB_LastCrc, name);
	else if (!menu.game_prefs && GameDB_LastCrcOk) Sys_Log("Games.db: no entry for CRC %08lX (%s)", GameDB_LastCrc, name);
}

static void game_prefs_save(void)
{
	char name[SYS_PATH + 8], msg[SYS_PATH + 40];
	FILE *f;
	game_prefs_name(name);
#ifndef NO_SAFEFILES
	{
	char tmp[SYS_PATH + 40];
	if (!Host_NameKept(name)) { sprintf(msg, "The name is too long for this disk\n%s", name); Sys_MenuError(msg); return; }
	f = settings_open(name, tmp);
#else
	f = fopen(name, "w");
#endif
	if (!f) { sprintf(msg, "Can't write game settings\n%s", name); Sys_MenuError(msg); return; }
	fprintf(f, "; Arnold game settings\nsound=%d\nhires=%d\njoykeys=%d\ntall=%d\nwide=%d\n", menu.sound, menu.hires, joykeys, menu.tall, menu.wide);
	if (menu.rtg != global_rtg) fprintf(f, "rtg=%d\n", menu.rtg);
	if (remap_str[0]) fprintf(f, "remap=%s\n", remap_str);
	if (menu.diskwrite != global_diskwrite) fprintf(f, "diskwrite=%d\n", menu.diskwrite);
	if (menu.fasttape != global_fasttape) fprintf(f, "fasttape=%d\n", menu.fasttape);
	if (menu.tapesound != global_tapesound) fprintf(f, "tapesound=%d\n", menu.tapesound);
	if (menu.autotape != global_autotape) fprintf(f, "autotape=%d\n", menu.autotape);
#ifndef NO_AUTODISK
	if (menu.autodisk != global_autodisk) fprintf(f, "autodisk=%d\n", menu.autodisk);
#endif
	if (menu.scan != global_scan) fprintf(f, "scanlines=%s\n", Sys_ScanWords[menu.scan > 0 && menu.scan < SYS_SCANS ? menu.scan : 0]);
#ifndef NO_SAFEFILES
	if (!settings_close(f, tmp, name)) { sprintf(msg, "Can't write game settings (disk full?)\n%s", name); Sys_MenuError(msg); return; }
	}
#else
	fclose(f);
#endif
	menu.game_prefs = 1;
}

static void game_prefs_forget(void)
{
	char name[SYS_PATH + 8];
	game_prefs_name(name);
#ifndef NO_SAFEFILES
	if (Host_NameKept(name))   /* else it is another file: the game itself, on a volume that cuts names */
#endif
	remove(name);
	menu.game_prefs = 0;
	menu.sound = global_sound; menu.hires = global_hires; joykeys = global_joykeys; menu.tall = global_tall; menu.wide = global_wide; menu.rtg = global_rtg;
	menu.diskwrite = global_diskwrite;
	menu.fasttape = global_fasttape; menu.tapesound = global_tapesound; menu.scan = global_scan; menu.autotape = global_autotape;
#ifndef NO_AUTODISK
	menu.autodisk = global_autodisk;
#endif
	remap_parse(global_remap);
}

static int load_media(const char *what, const char *name, unsigned char **pp, unsigned long *pl)
{
	char msg[SYS_PATH + 40];
	if (!name[0]) return 0;
	if (Host_LoadFile(name, pp, pl)) return 1;
	sprintf(msg, "Can't load %s\n%s", what, name);
	Sys_MenuError(msg);
	return 0;
}

/* Disks in the drives, by file name. A change made in the menu is applied on
 * Continue and Reset as well as on Power ON, so a multi-disk game can have its
 * next disk put in without a power cycle, and Eject really empties the drive
 * (before 16 Oct 2026 an ejected disk stayed in, and the loaded file was
 * never freed). The core keeps its own copy of the image. */
static char disk_in[2][SYS_PATH];
/* Disk write-back (22 Oct 2026): the file as loaded (or as last written) is
 * kept per drive as the template for cpc/diskimage/dskwrite.c. A drive the
 * machine changed is written back when the menu opens (Help), on Eject, when
 * another disk goes in, on Power ON and on Exit, if "Write disks back" is on.
 * A write that fails (write-protected file or volume, disk full) is logged and
 * shown once in the menu status line; the changes then stay in memory only. */
static unsigned char *disk_img[2];
static unsigned long disk_len[2];
static int disk_wbfail[2];
static int disk_written[2];           /* save states: written back since it went in (a state then carries it) */
static void flush_disk(int drive, const char *when)
{
	char msg[DSKWRITE_MSG];
	int r;
#ifndef NO_WBRETRY
	/* tried again each time (24 Dec 2026): after one failure nothing more was written until the disk came
	 * out, even with the disk's write protection off again or room made on it */
	if (!menu.diskwrite || !disk_in[drive][0] || !disk_img[drive]) return;
#else
	if (!menu.diskwrite || !disk_in[drive][0] || !disk_img[drive] || disk_wbfail[drive]) return;
#endif
	if (!DiskImage_IsImageDirty(drive)) return;
	r = DskWrite_Flush(drive, disk_in[drive], &disk_img[drive], &disk_len[drive], msg);
	if (r == 0) return;
#ifndef NO_WBRETRY
	if (r > 0) disk_wbfail[drive] = 0;
#endif
	if (r > 0) disk_written[drive] = 1;   /* save states: the file is no longer what the game started with */
	Sys_Log("drive %c (%s): '%s' %s", 'A' + drive, when, disk_in[drive], msg);
	if (r < 0) {
		disk_wbfail[drive] = 1;
		sprintf(menu.status, "Disk %c not saved: ", 'A' + drive);
		strncat(menu.status, msg + 13, sizeof menu.status - strlen(menu.status) - 1);   /* past "not written: " */
	}
}
static void flush_disks(const char *when) { flush_disk(0, when); flush_disk(1, when); }
static void drop_image(int drive)
{
	if (disk_img[drive]) free(disk_img[drive]);
	disk_img[drive] = NULL; disk_len[drive] = 0; disk_wbfail[drive] = 0;
}
static void apply_disk(int drive, const char *name)
{
	unsigned char *data; unsigned long len;
	char msg[SYS_PATH + 40];
	if (!strcmp(disk_in[drive], name)) return;
	flush_disk(drive, name[0] ? "disk change" : "eject");
	if (!name[0]) {
		DiskImage_RemoveDisk(drive);
		disk_in[drive][0] = 0;
		drop_image(drive);
		Sys_Log("drive %c: ejected", 'A' + drive);
		return;
	}
	if (!load_media("disk", name, &data, &len)) return;
	if (DiskImage_InsertDisk(drive, data, len) != ARNOLD_STATUS_OK) {
		sprintf(msg, "Not a CPC disk image\n%s", name);
		Sys_MenuError(msg);
		free(data);
	} else {
		strncpy(disk_in[drive], name, SYS_PATH - 1);
		drop_image(drive);
		disk_img[drive] = data; disk_len[drive] = len;   /* kept: the write-back template */
		disk_written[drive] = 0;
		Sys_Log("drive %c: '%s', %lu bytes", 'A' + drive, name, len);
	}
}
static void apply_disks(void) { apply_disk(0, menu.diska); apply_disk(1, menu.diskb); }

/* The tape in the deck, by file name, applied like the disks: on Power ON
 * (always from the start), and on Continue / Reset when the menu changed it
 * (a new tape, Eject) or asked for Rewind. Reset keeps the tape position, as
 * on the real machine. Only .cdt (TZX) images; tape writing is not supported. */
static void tape_pos(void)
{
	if (tape_in[0]) sprintf(menu.tapepos, "Tape %d/%d  ", TapeImage_GetCurrentBlock() + (TapeImage_IsPlayable() ? 1 : 0), TapeImage_GetNumBlocks());
	else menu.tapepos[0] = 0;
}
static void apply_tape(int force)
{
	unsigned char *data; unsigned long len;
	char msg[SYS_PATH + 40];
	const char *name = menu.tape;
	if (!force && !strcmp(tape_in, name)) {
		if (menu.tape_rewind && tape_in[0]) { TapeImage_RewindToStart(); Sys_Log("tape: rewound"); }
		menu.tape_rewind = 0;
		return;
	}
	menu.tape_rewind = 0;
	if (tape_in[0]) { TapeImage_Remove(); CPC_SetCassetteType(CASSETTE_TYPE_NONE); tape_in[0] = 0; TapeAuto_Stop(); }   /* an auto-start in progress was for that tape */
	if (!name[0]) { Sys_Log("tape: ejected"); return; }
	if (!load_media("tape", name, &data, &len)) return;
	if (TapeImage_Insert(data, len) != ARNOLD_STATUS_OK) {
		CPC_SetCassetteType(CASSETTE_TYPE_NONE);
		sprintf(msg, "Not a CPC tape image (.cdt)\n%s", name);
		Sys_MenuError(msg);
	} else {
		strncpy(tape_in, name, SYS_PATH - 1);
		Sys_Log("tape: '%s', %lu bytes, %d blocks", name, len, TapeImage_GetNumBlocks());
	}
	free(data);   /* the core keeps its own copy */
}

/* Auto-start tapes (1.5, tapeauto.c): after Power ON, or a Reset with the tape at
 * its start, a tape game (a tape in the deck and no disk in drive A, or a 464; on
 * the Plus only with the system cartridge, never on the GX4000) gets its load
 * command typed: RUN" on the 464, |TAPE then RUN" on the 664, 6128 and Plus (f1
 * first for the Plus's BASIC), then Space at "Press PLAY then any key". A key
 * script run (tests) types its own keys, so it auto-starts only with AUTOTAPE=1. */
static void tape_autostart(const char *why)
{
	int model = menu.running_model, kind;
	const char *c = menu.cart, *e = c + strlen(c);
	TapeAuto_Stop();
	if (!menu.autotape || !tape_in[0] || (script_on && autotape_arg != 1)) return;
	if (model == SYS_MODEL_GX4000 || (disk_in[0][0] && model != SYS_MODEL_464)) return;
	if (model == SYS_MODEL_PLUS && !(e - c >= 10 && !kwcmp(e - 10, "SYSTEM.CPR"))) return;   /* a game cartridge starts itself */
	kind = model == SYS_MODEL_464 ? TAPEAUTO_464 : model == SYS_MODEL_PLUS ? TAPEAUTO_PLUS : TAPEAUTO_DISC;
	TapeAuto_Start(kind);
	Sys_Log("tape: auto-start on %s: %s", why, kind == TAPEAUTO_464 ? "RUN\"" : kind == TAPEAUTO_PLUS ? "f1, |TAPE, RUN\"" : "|TAPE, RUN\"");
}

#ifndef NO_AUTODISK
/* Auto-start disks (2.3; asked for by Lupa's author, for Lupa launchers): after Power ON, or a
 * Reset, with a disk in drive A on a 664, 6128 or Plus (the Plus only with the
 * system cartridge: f1 for BASIC first), the core's AMSDOS autorun (the
 * Windows Arnold's: cpc/amsdos.c) reads the disk's directory and gives RUN"
 * with the program to run, or |CPM for a boot disk; tapeauto.c types it. A
 * disk with no program it can pick (none, or two that look the same) is left
 * at BASIC (the Plus gets f1 for it, so its menu doesn't time out into the
 * cartridge's game). A tape being auto-started goes first; key script runs
 * (tests) only with AUTODISK=1. */
#include "../cpc/amsdos.h"
static void disk_autostart(const char *why)
{
	static unsigned char buf[5 * 512];   /* the core wants at least 5 sectors */
	char cmd[64];
	int model = menu.running_model, r;
	const char *c = menu.cart, *e = c + strlen(c);
	if (TapeAuto_Active()) return;
	if (!menu.autodisk || !disk_in[0][0] || (script_on && autodisk_arg != 1)) return;
	if (model != SYS_MODEL_664 && model != SYS_MODEL_6128 && model != SYS_MODEL_PLUS) return;   /* the 464 and GX4000 have no disc drive */
	if (model == SYS_MODEL_PLUS && !(e - c >= 10 && !kwcmp(e - 10, "SYSTEM.CPR"))) return;   /* a game cartridge starts itself */
	memset(cmd, 0, sizeof cmd);
	r = AMSDOS_GenerateAutorunCommand(buf, cmd);
	if (r != AUTORUN_OK || !TapeAuto_StartDisk(model == SYS_MODEL_PLUS, cmd)) {
		const char *no = r == AUTORUN_TOO_MANY_POSSIBILITIES ? "more than one program could be the one" : r != AUTORUN_OK ? "no program found" : "can't type the name";
		if (model == SYS_MODEL_PLUS) { TapeAuto_StartDisk(1, ""); Sys_Log("disk: no auto-start on %s: %s; f1 for BASIC", why, no); }
		else Sys_Log("disk: no auto-start on %s: %s", why, no);
		return;
	}
	cmd[strcspn(cmd, "\n")] = 0;
	Sys_Log("disk: auto-start on %s: %s%s", why, model == SYS_MODEL_PLUS ? "f1, " : "", cmd);
}
#endif

/* System ROMs of the plain CPCs (19 Oct 2026), from the drawer like
 * system.cpr: roms/cpc464, cpc664, cpc6128 (os.rom, basic.rom) and
 * roms/amsdos.rom; the English ROMs Arnold ships. Loaded on the Power ON that
 * needs them and kept (the core points into them). */
static unsigned char *rom_os, *rom_basic, *rom_dos;
static int rom_model = -1;
static int load_rom(const char *name, unsigned char **pp)
{
	unsigned char *d; unsigned long l;
	if (!load_media("system ROM", name, &d, &l)) return 0;
	if (l < 16384) { char msg[SYS_PATH + 40]; sprintf(msg, "Not a 16K ROM\n%s", name); Sys_MenuError(msg); free(d); return 0; }
	if (*pp) free(*pp);
	*pp = d;
	return 1;
}
static int load_cpc_roms(int model)
{
	static const char *dir[] = { "cpc464", "cpc664", "cpc6128" };
	char n[64];
	unsigned char *os = NULL, *basic = NULL, *dos = NULL;
	if (rom_model == model) return 1;
	/* all three into new buffers first: the running machine (Continue is still
	 * offered when this Power ON fails) reads the old ones through the core's
	 * pointers, so they are only replaced once every file has loaded; power_on
	 * hands the new ones to the core straight after */
	sprintf(n, "PROGDIR:roms/%s/os.rom", dir[model]);
	if (!load_rom(n, &os)) return 0;
	sprintf(n, "PROGDIR:roms/%s/basic.rom", dir[model]);
	if (!load_rom(n, &basic)) { free(os); return 0; }
	if (model != SYS_MODEL_464 && !rom_dos && !load_rom("PROGDIR:roms/amsdos.rom", &dos)) { free(os); free(basic); return 0; }
	if (rom_os) free(rom_os);
	if (rom_basic) free(rom_basic);
	rom_os = os; rom_basic = basic;
	if (dos) rom_dos = dos;
	rom_model = model;
	Sys_Log("system ROMs: %s loaded", dir[model]);
	return 1;
}

/* ---- Save states (1.4, 28 Oct 2026; cpc/savestate.c) ----------------------
 * PROGDIR:States/<game>.<id>.<slot>.sna (2.6, end of file; before: <game>.<slot>.sna; the drawer is made when missing), <game> the
 * file part, without its extension, of the cartridge (or disk A / tape for a
 * disk or tape game, as game settings use) the machine was powered on with.
 * Saved from the menu (Project > Save state) or with Left Amiga + F1-F4 while
 * playing; loaded with Project > Load state (2.6: the menu stays, Continue plays it) or
 * Right Amiga + F1-F4. A state is for the same machine model and cartridge;
 * disks and tapes it needs are named in the refusal. Disks with changes not
 * written back, or written back since they went in, are kept in the state. */
static const char *file_part(const char *p) { const char *f = p, *q; for (q = p; *q; q++) if (*q == '/' || *q == ':' || *q == '\\') f = q + 1; return f; }
static char state_game[SYS_PATH], state_cart[SYS_PATH];
static char state_note[320];          /* the last state action, for the menu's status line (or a requester) */
static unsigned char *state_buf;      /* the file a menu load has checked */
static unsigned long state_len; STATE_FWD
static void state_poweron(void)
{
	const char *m = game_media(), *f = m, *p;
	char *dot;
	for (p = m; *p; p++) if (*p == '/' || *p == ':') f = p + 1;
	strncpy(state_game, f, SYS_PATH - 1); state_game[SYS_PATH - 1] = 0;
	dot = strrchr(state_game, '.');
	if (dot && dot != state_game) *dot = 0;
	if (!state_game[0]) strcpy(state_game, "Arnold");
	strncpy(state_cart, menu.cart, SYS_PATH - 1);
	disk_written[0] = disk_written[1] = 0; STATE_IDENT(m)
}
static void STATE_OLDPATH(int slot, char *out) { sprintf(out, "PROGDIR:States/%.200s.%d.sna", state_game, slot); }
/* the slot labels for the Project menu: whether each one holds a state of this game */
static void state_labels(void)
{
	int i;
	for (i = 0; i < SYS_STATE_SLOTS; i++) {
		char p[SYS_PATH + 32]; FILE *f;
		STATE_FIND(i + 1, p);
		f = menu.can_continue ? fopen(p, "rb") : NULL;
		if (f) { long n; fseek(f, 0, SEEK_END); n = ftell(f); fclose(f); sprintf(menu.state_label[i], "Slot %d (%ld KB)", i + 1, (n + 1023) / 1024); }
		else sprintf(menu.state_label[i], "Slot %d%s", i + 1, menu.can_continue ? " (empty)" : "");
	}
}
/* host data in a state, as the headless host writes it too (8-byte big-endian values):
 * "ARNH", the key script's frame, the sound's DC filter (x l/r, y l/r, on), the host
 * (1 headless, 2 Amiga), then here the GX4000 auto-start count and (1.5) the tape auto-start */
#define STATE_HOSTN 11   /* 1.5: + the tape auto-start (kind, frame); 1.4 states have 9 */
#define STATE_HOSTN14 9
#define STATE_HOSTMAGIC 0x41524E48L
static void state_put8(unsigned char *p, long v) { int i; unsigned long u = (unsigned long)v; for (i = 7; i >= 4; i--) { p[i] = (unsigned char)u; u >>= 8; } for (i = 3; i >= 0; i--) p[i] = v < 0 ? 0xff : 0; }
static long state_get8(const unsigned char *p) { return (long)(((unsigned long)p[4] << 24) | ((unsigned long)p[5] << 16) | ((unsigned long)p[6] << 8) | p[7]); }
static int save_state(int slot)
{
	char path[SYS_PATH + 32], tmp[SYS_PATH + 40], msg[300];
	unsigned char blob[8 * STATE_HOSTN], *d; unsigned long l;
	long v[STATE_HOSTN];
	SAVESTATE_INFO info;
	FILE *f; int ok, i;
	memset(&info, 0, sizeof info);
	info.cart_name = state_cart; info.disk_name[0] = disk_in[0]; info.disk_name[1] = disk_in[1]; info.tape_name = tape_in;
	info.embed_disk[0] = disk_written[0]; info.embed_disk[1] = disk_written[1];
	v[0] = STATE_HOSTMAGIC; v[1] = script_frame;
	Sys_AudioDcState(v + 2, 0);
	v[7] = 2; v[8] = gx_autostart;
	TapeAuto_GetState(v + 9);
	for (i = 0; i < STATE_HOSTN; i++) state_put8(blob + 8 * i, v[i]);
	info.host = blob; info.hostlen = sizeof blob;
	if (!SaveState_Save(&d, &l, &info, msg, sizeof msg)) {
		snprintf(state_note, sizeof state_note, "State %d not saved: %s", slot, msg);
		Sys_Log("state: %s", state_note);
		return 0;
	}
	Sys_MakeDir("PROGDIR:States");
	state_path(slot, path);
#ifndef NO_SAFEFILES
	/* a volume that cuts names: slots 1 to 4 of a long name would be one file */
	if (!Host_NameKept(path)) {
		free(d);
		snprintf(state_note, sizeof state_note, "State %d not saved: can't write, the name is too long for this disk", slot);
		Sys_Log("state: %s (%s)", state_note, path);
		return 0;
	}
	beside(path, tmp);
#else
	sprintf(tmp, "%s.tmp", path);
#endif
	f = fopen(tmp, "wb");
	ok = f && fwrite(d, 1, l, f) == l;
	if (f && fclose(f)) ok = 0;
	free(d);
	if (ok) { remove(path); ok = rename(tmp, path) == 0; }
	else remove(tmp);
	if (ok) snprintf(state_note, sizeof state_note, "Saved state %d (%lu KB): %.40s", slot, (l + 1023) / 1024, file_part(path));
	else snprintf(state_note, sizeof state_note, "State %d not saved: can't write %.50s", slot, path);
	Sys_Log("state: %s (%s)", state_note, path);
	return ok;
}
/* the reason in state_note in a few words, for the hotkeys' on-screen message */
static const char *state_why(void)
{
	static const struct { const char *in, *out; } w[] = {
		{ "another cartridge", "other cart" }, { "set up differently", "other setup" }, { "This state is for a", "other model" },
		{ "system ROMs", "other ROMs" }, { "needs tape", "needs tape" }, { "needs disk", "needs disk" },
		{ "another version", "other version" }, { "damaged", "damaged" }, { "Not a CPC snapshot", "not a state" },
		{ "memory", "no memory" }, { "can't write", "can't write" }, { "KC Compact", "KC Compact" }, { "sampled", "WAV tape" } };
	int i;
	for (i = 0; i < (int)(sizeof w / sizeof w[0]); i++) if (strstr(state_note, w[i].in)) return w[i].out;
	return "error";
}
/* read a slot's file into state_buf: 1 = there */
static int state_read(int slot)
{
	char path[SYS_PATH + 32];
	free(state_buf); state_buf = NULL; state_len = 0;
	STATE_FIND(slot, path);
	if (Host_LoadFile(path, &state_buf, &state_len)) return 1;
	snprintf(state_note, sizeof state_note, "Slot %d has no state of %.50s", slot, state_game);
	return 0;
}
/* the menu's Load state: the file must be one this machine can take (nothing changes yet) */
static int state_check(int slot)
{
	char msg[300];
	if (!state_read(slot)) return 0;
	if (SaveState_Check(state_buf, state_len, msg, sizeof msg) == 1) return 1;
	snprintf(state_note, sizeof state_note, "State %d: %s", slot, msg[0] ? msg : "not an Arnold save state");
	return 0;
}
#ifndef NO_STARTSTATE
#define STATE_FILE (-1)   /* load_state's "slot": the .sna given at start (icon, Shell, Lupa) */
static char state_file[SYS_PATH];
#endif
#ifndef NO_LOADSTAY
static int menu_loaded;   /* a state loaded in the menu, not played yet: the picture and its colours are the old ones */
#endif
/* load state_buf (read by state_read / state_check) */
static int load_state(int slot)
{
	char msg[300];
	SAVESTATE_LOADED ld;
	int r, d;
	r = SaveState_Load(state_buf, state_len, msg, sizeof msg, &ld);
	if (r != SAVESTATE_EXACT) {
		if (r == SAVESTATE_PLAIN) TapeAuto_Stop();   /* another machine now: nothing to type for */
		if (r == SAVESTATE_PLAIN) snprintf(state_note, sizeof state_note, "Slot %d: a plain snapshot, loaded the lossy way", slot);
#ifndef NO_STARTSTATE
		else if (slot == STATE_FILE) snprintf(state_note, sizeof state_note, "State not loaded: %s", msg);
#endif
		else snprintf(state_note, sizeof state_note, "State %d not loaded: %s", slot, msg);
		Sys_Log("state: %s", state_note);
		return r == SAVESTATE_PLAIN;
	}
	if (ld.hostlen >= 8 * 8 && state_get8(ld.host) == STATE_HOSTMAGIC) {
		long v[STATE_HOSTN]; int i, n = (int)(ld.hostlen / 8);
		for (i = 0; i < STATE_HOSTN && i < n; i++) v[i] = state_get8(ld.host + 8 * i);
#ifndef NO_STARTSTATE
		if (slot != STATE_FILE)   /* a key script given with the file starts at its own frame 0 */
#endif
		script_frame = v[1];
		Sys_AudioDcState(v + 2, 1);
		gx_autostart = (v[7] == 2 && n >= STATE_HOSTN14) ? (int)v[8] : 0;
		if (v[7] == 2 && n >= STATE_HOSTN) TapeAuto_SetState(v + 9); else TapeAuto_Stop();
#ifndef NO_STARTSTATE
		if (slot != STATE_FILE)
#endif
		if (script_on) KeyScript_Seek(script_frame);
	}
	/* the drives and the deck as the state has them */
	for (d = 0; d < 2; d++) {
		char *menu_disk = d ? menu.diskb : menu.diska;
		if (ld.disk[d] == 1) { disk_in[d][0] = 0; menu_disk[0] = 0; drop_image(d); }
		else if (ld.disk[d] == 2) {
			/* the state's own copy of its disk: written back to the file it came from
			 * if that is the disk in the drive now, else kept in memory only */
#ifndef NO_SAMEDISK
			/* the same name is not enough (24 Dec 2026): another game's Disk1.dsk was written over */
			if (disk_in[d][0] && !strcmp(file_part(disk_in[d]), ld.disk_name[d]) && !DskWrite_SameDisk(d, disk_img[d], disk_len[d])) {
				Sys_Log("state: drive %c: its disk is not the '%s' in the drive: kept in memory, the file is left alone", 'A' + d, disk_in[d]);
				disk_in[d][0] = 0; menu_disk[0] = 0; drop_image(d);
			} else
#endif
			if (strcmp(file_part(disk_in[d]), ld.disk_name[d])) { disk_in[d][0] = 0; menu_disk[0] = 0; drop_image(d); }
			else disk_written[d] = 1;
		}
	}
	if (ld.tape) { tape_in[0] = 0; menu.tape[0] = 0; }
	/* the keyboard and joystick as they are now, not as they were when saved (a key
	 * script is the input of a test run: its keys stay as the state has them) */
#ifndef NO_STARTSTATE
	if (slot == STATE_FILE) CPC_ClearKeyboard(); else
#endif
	if (!script_on) CPC_ClearKeyboard();
	kb_joy = 0; joy_prev = 0; JOY2_RESET
#ifndef NO_STARTSTATE
	if (slot == STATE_FILE) snprintf(state_note, sizeof state_note, "Loaded state %.60s", file_part(state_file));
	else
#endif
	snprintf(state_note, sizeof state_note, "Loaded state %d of %.50s", slot, state_game);
	Sys_Log("state: %s", state_note);
	return 1;
}

/* Power ON: the chosen model's hardware, its ROMs or the cartridge, reset,
 * disks in. Models (19 Oct 2026): 464 (64K, tape only: no disc interface),
 * 664 (64K, disc), 6128 (128K, disc), 6128 Plus (cartridge, 128K, disc) and
 * GX4000 (cartridge, 64K, no disc interface, no keyboard). */
static int power_on(void)
{
	unsigned char *data = NULL; unsigned long len = 0;
	int model = menu.model >= 0 && menu.model < SYS_MODELS ? menu.model : SYS_MODEL_PLUS;
	int plus = model == SYS_MODEL_PLUS || model == SYS_MODEL_GX4000;
	flush_disks("power on");   /* before the next game's prefs can change diskwrite */
	if (plus) {
		/* no cartridge chosen (z00p ejected it to boot a disk, 17 Oct 2026): the
		 * Plus needs one, so the system cartridge (BASIC + AMSDOS) goes in */
		if (!menu.cart[0]) strcpy(menu.cart, "PROGDIR:roms/system.cpr");
		if (!load_media("cartridge", menu.cart, &data, &len)) return 0;
		Sys_Log("cartridge '%s': %lu bytes", menu.cart, len);
		{
			/* Cartridge_Insert ignores a file that is not a cartridge and keeps the
			 * last one, so check it before anything changes (it would run the
			 * previous game, or none, without a word) */
			extern BOOL Cartridge_ValidateCartridge(const unsigned char *pData, int FileSize);
			if (len < 12 || !Cartridge_ValidateCartridge(data, (int)len)) {
				char msg[SYS_PATH + 40];
				sprintf(msg, "Not a CPC+ cartridge (.cpr)\n%s", menu.cart);
				Sys_MenuError(msg);
				free(data);
				return 0;
			}
		}
	} else if (!load_cpc_roms(model)) return 0;
	game_prefs_apply();
	if (plus) {
		if (cart_data) free(cart_data);
		cart_data = data;
		CPC_SetHardware(CPC_HW_CPCPLUS);
		Cartridge_Insert(data, len);
	} else {
		CPC_SetOSRom(rom_os);
		CPC_SetBASICRom(rom_basic);
		CPC_SetDOSRom(model == SYS_MODEL_464 ? NULL : rom_dos);
		CPC_SetHardware(CPC_HW_CPC);
	}
	if (model == SYS_MODEL_464 || model == SYS_MODEL_GX4000) Amstrad_DiscInterface_DeInstall();
	else Amstrad_DiscInterface_Install();
	if (model == SYS_MODEL_6128 || model == SYS_MODEL_PLUS) Amstrad_RamExpansion_Install();
	else Amstrad_RamExpansion_DeInstall();
	/* a power cycle, not just a reset (18 Oct 2026): memory cleared and the
	 * paletted renderer's colours freed, so a game starts as it does from cold
	 * whatever ran before it */
	{ extern void CPC_PowerCycleMemory(void), Palette_Reset(void); CPC_PowerCycleMemory(); Palette_Reset(); }
	CPC_Reset();
	menu.running_model = model;
	gx_autostart = (model == SYS_MODEL_GX4000 && strstr(menu.cart, "system.cpr")) ? 150 : 0;   /* about 3 s, see Host_ProcessSystemEvents */
	Sys_Log("power on: %s, reset done", Sys_ModelNames[model]);
	state_poweron();   /* the game the states are named after */
	/* power cycle: both drives reloaded from their files */
	DiskImage_RemoveDisk(0); DiskImage_RemoveDisk(1);
	disk_in[0][0] = disk_in[1][0] = 0;
	drop_image(0); drop_image(1);
	apply_disks();
	apply_tape(1);   /* the tape from the start */
	tape_autostart("power on");
#ifndef NO_AUTODISK
	disk_autostart("power on");
#endif
	return 1;
}

extern void (*Render_LineChangedHook)(int SurfaceLine);

/* RTG: after Help the emulation screen stays up until the menu screen is open in front of it
 * (Sys_Menu calls this), so neither Workbench nor an AGA screen shows in between */
static void release_emulation_display(void)
{
	if (display_open) { Sys_CloseDisplay(); display_open = 0; }
}

static int open_emulation(void)
{
	Render_LineChangedHook = Sys_MarkLineDirty;   /* convert only lines the core changed */
	/* HIRES: 768-pixel lines (CPC mode 2 at full width) on a hires screen; the
	 * default halves them to 384 for a lores screen (modes 0 and 1 exact). */
	if (display_open) { Sys_CloseDisplay(); display_open = 0; }
	Sys_WideScreen = menu.wide;
	Sys_TallScreen = menu.tall;   /* TALL: all 272 lines (amiga_sys.c) */
	Sys_RtgWanted = menu.rtg;     /* RTG screen (pilot): tried first, the AGA screen if there is none */
	Sys_RtgScan = menu.scan;      /* RTG scanlines (1.2) */
	Render_SetRenderingAccuracyForWindowedMode(menu.hires ? RENDERING_ACCURACY_HIGH : RENDERING_ACCURACY_LOW);
#ifndef NO_NEEDAGA
	if (!Render_SetDisplayWindowed()) { Sys_MenuError(Sys_DisplayError()); return 0; }
#else
	if (!Render_SetDisplayWindowed()) { Sys_MenuError("Can't open the display"); return 0; }
#endif
	/* Timing (19 Oct 2026). A 50 Hz display: one CPC frame per VBlank and Paula
	 * fed from the VBlank, as tuned on PAL. Any other rate (NTSC 60 Hz):
	 * - Game speed "50 Hz": the E-clock paces the frames, Paula's own interrupt
	 *   feeds it, and the period makes a block of 444 samples last one CPC
	 *   frame (19968 us) for this machine's chip clock; the frame time is set
	 *   to that block's exact length so sound and emulation never drift.
	 * - "Follow display": one frame per VBlank (60 Hz: 20% fast, as before),
	 *   with the period shortened so the blocks keep up. */
	{
		unsigned long clk = Sys_ChipClock(), fus, target;
		int period, audint, timer, ahi, speed = menu.speed;
		/* RTG screen: there is no RTG VBlank to follow (rtgfw never waits for the board's
		 * refresh), so "Follow display" means the CPC's 50 Hz there (DESIGN.md 7) */
		if (Sys_RtgActive && speed) { speed = 0; Sys_Log("pacing: RTG screen: Follow display has no meaning, the CPC's 50 Hz"); }
		if (Sys_Display50Hz()) { period = AUD_PERIOD; audint = 0; timer = 0; fus = 20000; }
		else {
			target = speed ? Sys_DisplayFrameUs : 19968;
			period = (int)(((unsigned long long)target * clk + 444ULL * 500000ULL) / (444ULL * 1000000ULL));
			if (period < 124) period = 124;
			audint = 1; timer = !speed;
			fus = speed ? Sys_DisplayFrameUs : (unsigned long)(444ULL * period * 1000000ULL / clk);
		}
		Sys_SetPacing(timer, fus);
#ifdef SOUNDMENU
		/* Sound Output AHI (the Sound menu): on either screen, in the chosen mode; a 68040 or 68060.
		 * AHI wanted but Paula plays (no driver, another program has it, it stopped): try again on each Continue */
		ahi = menu.ahiout && Sys_AhiAllowed();
		if (audio_open && (period != aud_period || audint != aud_int || ahi != Sys_AudioAhi || (ahi && (!Sys_AudioAhiOn() || menu.ahimode != Sys_AudioAhiMode)))) { Sys_AudioClose(); audio_open = 0; }
		aud_period = period; aud_int = audint; Sys_AudioAhi = ahi; Sys_AudioAhiMode = menu.ahimode;
#else
		ahi = menu.hdmisound && Sys_RtgActive;
		/* HDMI wanted but Paula plays (another program had the driver): try again on each Continue */
		if (audio_open && (period != aud_period || audint != aud_int || ahi != Sys_AudioAhi || (ahi && !Sys_AudioAhiOn()))) { Sys_AudioClose(); audio_open = 0; }
		aud_period = period; aud_int = audint; Sys_AudioAhi = ahi;
#endif
	}
	Sys_AudioTone = menu.tone;   /* hdmifilt: the sound's low-pass, Paula and HDMI, from this Continue */
	if (menu.sound && !audio_open && Sys_AudioOpen(aud_period, AUD_SAMPLES, aud_int)) {
		audio_open = 1; CPC_SetAudioActive(TRUE);
#ifdef SOUNDMENU
		menu.ahifail = Sys_AudioAhi && !Sys_AudioAhiOn();   /* the menu after the game says why (sound_report) */
#else
		menu.hdmifail = Sys_AudioAhi && !Sys_AudioAhiOn();
		if (menu.hdmifail) strcpy(menu.status, "HDMI sound not available: playing on Paula");
#endif
	}
	if (!menu.sound && audio_open) { Sys_AudioClose(); audio_open = 0; CPC_SetAudioActive(FALSE); }
	/* RTG frames timed to the HDMI refresh (sonic16): when nothing ties them to Paula's rate, i.e.
	 * with HDMI sound (AHI follows the rate) or no sound. RTGLOCK=0 never, 2 also with Paula (tests:
	 * Paula then drops a block every ~14 s). */
	Sys_PaceLock = Sys_RtgActive && (rtglock == 2 || (rtglock == 1 && (!audio_open || Sys_AudioAhiOn())));
	if (!Sys_PaceLock) Sys_AudioLock(0);
	/* vsync19 (z00p, 9 Nov 2026: the picture stopped on RTG with Paula, the music went on): the anchor pan below
	 * the emulator only when its frames are timed to the HDMI refresh (it is then idle before each blank). Untimed,
	 * its busy part can sit on the blank for seconds (the rates differ by ~30 us a frame) and the pan, below it,
	 * never saw a blank: no writes until the phase drifted off. */
	rtg_x_pan_lowpri = pan_lowpri_arg >= 0 ? pan_lowpri_arg : Sys_PaceLock;
	CPC_ClearKeyboard();
	/* and the joystick state with it: a joy key held when Help was pressed is
	 * released in the menu, which kept its bit in kb_joy (the real joystick's
	 * same direction then did nothing until that key was tapped again);
	 * joy_prev 0: the next frame sets whatever is really held */
	kb_joy = 0; joy_prev = 0; JOY2_RESET
	/* an Amiga key let go in the menu never reached host_key: not held any more (else F1
	 * would be taken as a save state hotkey) */
	amiga_held[0] = amiga_held[1] = 0; hk_request = 0;
	ffwd_key = 0;   /* fast-forward ends with the menu (the key-up went to the menu); Host_Throttle sees the change */
	Sys_Log("emulation: screen open%s, sound %s", Sys_RtgActive ? " (RTG)" : "", audio_open ? "on" : "off");
	return 1;
}

#ifndef NO_LUPA
/* PROFILE=: 0 AUTO, 1 FAST, 2 030 (Arnold has one profile: it runs FAST, rc 5), -1 not a profile word (rc 5) */
static int lupa_profile(const char *v)
{
	return !kwcmp(v, "AUTO") ? 0 : !kwcmp(v, "FAST") ? 1 : !kwcmp(v, "030") ? 2 : -1;
}
#endif

int main(int argc, char **argv)
{
	unsigned char *data; unsigned long len;
	const char *sna = NULL;
#ifndef NO_RTGMODE
	const char *rtgmode_word = NULL;   /* RTGMODE= (ToolType or Shell) */
#endif
#ifdef SOUNDMENU
	const char *ahimode_word = NULL;   /* AHIMODE= (ToolType or Shell) */
#endif
	int i, want_menu = 0, ndisk = 0, action, nosound = 0, hires = 0, tall = 0, wide = 0, media_given = 0, rtg = -1, scan = -1;
	int load_slot = 0, pending_load = 0;
	struct SysStart st;
#ifndef NO_LUPA
	int onegame = 0, profile = 0, rc = 0;   /* Lupa: ONEGAME, PROFILE=, the return code */

	for (i = 1; i < argc; i++) {          /* Shell, PROFILE=AUTO (the default) on a 68060: Arnold-060 runs instead */
		if (!kwncmp(argv[i], "PROFILE=", 8)) profile = lupa_profile(argv[i] + 8);
		else if (!kwcmp(argv[i], "PROFILE") && i + 1 < argc) profile = lupa_profile(argv[++i]);
	}
	if (argc > 0 && profile == 0) { int r = Sys_Rerun060(argc, argv); if (r >= 0) return r; }
#endif

	KeyScript_AmigaKey = amiga_key_code;   /* before KEYS= loads a script */
	strcpy(menu.cart, "PROGDIR:roms/system.cpr");
	strcpy(menu.prefs, "PROGDIR:Arnold.prefs");
	menu.sound = 1;
	menu.tone = 1;   /* hdmifilt: Sound tone soft (z00p, 4 Nov) */
#ifdef SOUNDMENU
	menu.hdmisound = -1;   /* not given (prefs_load, the HDMISOUND word) */
#endif
	menu.diskwrite = 1;
	menu.fasttape = 1; menu.tapesound = 0; menu.autotape = 1;
#ifndef NO_AUTODISK
	menu.autodisk = 1;
#endif
	menu.model = SYS_MODEL_PLUS; menu.running_model = -1;
	Sys_LogOpen();
	Sys_LogStart(argc);
	for (i = 1; i < argc; i++) Sys_Log("arg %d: %s", i, argv[i]);
	if (Sys_WBStart(argc, argv, &st)) {
#ifndef NO_LUPA
		if (!Sys_LupaProfile[0] || !kwcmp(Sys_LupaProfile, "AUTO")) { int r = Sys_Rerun060WB(&st); if (r >= 0) return r; }   /* a 68060: Arnold-060 */
#endif
		Sys_Log("wb start: prefs '%s' media '%s' menu %d skip %d", st.prefs, st.media, st.menu, st.skip);
		if (st.prefs[0]) strncpy(menu.prefs, st.prefs, SYS_PATH - 1);
		want_menu = st.menu; nosound = st.nosound; hires = st.hires;
		prefs_load();
		if (st.tall) menu.tall = 1;
		if (st.wide) menu.wide = 1;
		if (st.skip >= 0) skip_max = st.skip;
		if (st.refresh > 0) refresh = st.refresh;
		if (st.joykeys >= 0) joykeys = st.joykeys;
		if (st.remap[0]) remap_parse(st.remap);
		if (st.pad >= 0) Sys_PadType = st.pad;
#ifndef NO_PAD2
		if (st.pad2 >= 0) Sys_Pad2Type = st.pad2;
#endif
		if (st.speed >= 0) menu.speed = st.speed;
		if (st.video >= 0) menu.video = st.video;
		if (st.model >= 0) menu.model = st.model;
		if (st.diskwrite >= 0) menu.diskwrite = st.diskwrite;
		if (st.fasttape >= 0) menu.fasttape = st.fasttape;
		if (st.tapesound >= 0) menu.tapesound = st.tapesound;
		if (st.autotape >= 0) menu.autotape = autotape_arg = st.autotape;
#ifndef NO_AUTODISK
		if (st.autodisk >= 0) menu.autodisk = autodisk_arg = st.autodisk;
#endif
		if (st.hdmisound >= 0) menu.hdmisound = st.hdmisound;
#ifndef NO_USBPADS
		if (st.usbpads >= 0) menu.usbpads = st.usbpads;
#endif
#ifndef NO_BIGMENU
		if (st.bigmenu >= 0) Sys_BigMenu = st.bigmenu;
#endif
#ifndef NO_RTGMODE
		if (st.rtgmode[0]) rtgmode_word = st.rtgmode;
#endif
#ifdef SOUNDMENU
		if (st.ahimode[0]) ahimode_word = st.ahimode;
#endif
#ifndef NO_MEDIADIRS
		for (i = 0; i < SYS_MEDIAKINDS; i++) if (st.mediadir[i][0]) Sys_SetMediaDir(i, st.mediadir[i]);   /* CARTDIR= etc. over the prefs */
#endif
		if (st.rtglock >= 0) rtglock = st.rtglock;   /* rtg17: RTGLOCK ToolType */
		if (st.tone >= 0) menu.tone = st.tone;   /* hdmifilt: TONE ToolType */
		if (st.scan >= 0) scan = st.scan;
		if (st.rtg >= 0) rtg = st.rtg;
#ifndef NO_LUPA
		onegame = Sys_LupaOneGame;
		if (Sys_LupaProfile[0]) profile = lupa_profile(Sys_LupaProfile);
#endif
		if (st.tape[0]) strncpy(menu.tape, st.tape, SYS_PATH - 1);
		if (has_ext(st.media, ".cpr")) { strncpy(menu.cart, st.media, SYS_PATH - 1); media_given = 1; }
		else if (has_ext(st.media, ".dsk")) { strncpy(menu.diska, st.media, SYS_PATH - 1); menu.diskb[0] = 0; media_given = 1; }
		else if (has_ext(st.media, ".sna")) { sna = st.media; media_given = 1; }
		else if (has_ext(st.media, ".cdt")) { strncpy(menu.tape, st.media, SYS_PATH - 1); media_given = 1; }
		if (!media_given) want_menu = 1;          /* a bare preset icon: start in the menu */
	} else {
		for (i = 1; i < argc; i++)
			if (!kwncmp(argv[i], "P=", 2)) strncpy(menu.prefs, argv[i] + 2, SYS_PATH - 1);
#ifndef NO_LUPA
			else if (!kwncmp(argv[i], "PREFS=", 6)) strncpy(menu.prefs, argv[i] + 6, SYS_PATH - 1);   /* Lupa: PREFS= = P= */
			else if (!kwcmp(argv[i], "PREFS") && i + 1 < argc) strncpy(menu.prefs, argv[++i], SYS_PATH - 1);
#endif
		prefs_load();
		for (i = 1; i < argc; i++) {
			if (!kwcmp(argv[i], "NOSOUND")) nosound = 1;
			else if (!kwcmp(argv[i], "KEYLOG")) { extern int Sys_MenuKeyLog; keylog = fopen("PROGDIR:keys.log", "w"); Sys_MenuKeyLog = 1; }
			else if (!kwcmp(argv[i], "TURBO")) turbo = 1;
			else if (!kwcmp(argv[i], "PALALL")) Sys_PalAll = 1;
			else if (!kwcmp(argv[i], "ALLLINES")) Sys_AllLines = 1;
			else if (!kwcmp(argv[i], "NOVSHIFT")) Sys_NoVShift = 1;   /* vscroll A/B: plain buffers */
			else if (!kwcmp(argv[i], "AUDIT")) Sys_Audit = 1;         /* check chip RAM and the copper after every frame (slow) */
			else if (!kwcmp(argv[i], "SAFEFLIP")) Sys_SafeFlip = 1;
			else if (!kwcmp(argv[i], "OSD")) Sys_Osd = 1;
			else if (!kwcmp(argv[i], "NOCD32")) Sys_NoCD32 = 1;
			else if (!kwncmp(argv[i], "SKIP=", 5)) skip_max = atoi(argv[i] + 5);
			else if (!kwncmp(argv[i], "PANLOWPRI=", 10)) pan_lowpri_arg = atoi(argv[i] + 10);   /* vsync19: 0 = anchor pans at the vblank task's own priority, as 1.8; 1 = below the emulator; default: only with the HDMI lock */
			else if (!kwncmp(argv[i], "PANBACKOFF=", 11)) rtg_x_pan_backoff = atoi(argv[i] + 11);   /* vsync19: 0 = fixed anchor intervals, as 1.8 */
			else if (!kwncmp(argv[i], "PANMISS=", 8)) rtg_x_pan_testmiss = atoi(argv[i] + 8);   /* vsync19 test: 1 = every anchor pan misses its blank */
			else if (!kwncmp(argv[i], "PANFLIP=", 8)) rtg_x_pan_flip = atoi(argv[i] + 8);   /* flip18 test: 0 = anchors pan there and back, as 1.7 */
			else if (!kwncmp(argv[i], "PANMIRROR=", 10)) rtg_x_pan_mirror = atoi(argv[i] + 10);   /* rtg17 test: 0 = page 1 black, as 1.6 */
			else if (!kwncmp(argv[i], "PANLINES=", 9)) rtg_x_pan_lines = atoi(argv[i] + 9);   /* rtg17 test: -1 a page (default), 0 one pan to the same offset */
			else if (!kwncmp(argv[i], "PANFORBID=", 10)) rtg_x_pan_forbid = atoi(argv[i] + 10);   /* rtg17 test: 0 = anchor pans without Forbid */
#ifdef ISSUE1
#ifndef RTGFW_ISSUE1
#error "ISSUE1 (the PANSTUCK= test word) needs RTGFW_ISSUE1 too: rtg_x_pan_stuck lives in rtgfw.c"
#endif
			else if (!kwncmp(argv[i], "PANSTUCK=", 9)) { extern int rtg_x_pan_stuck; rtg_x_pan_stuck = atoi(argv[i] + 9); }   /* issue #1 test: a failed calibration leaves page 1 on show */
#endif
#ifndef NO_VBLFALLBACK
			else if (!kwncmp(argv[i], "VBLFALLBACK=", 12)) { extern int Sys_RtgVblFallback; Sys_RtgVblFallback = atoi(argv[i] + 12); }   /* issue #1 (2.1): 0 = as 2.0 */
#endif
			else if (!kwncmp(argv[i], "LEAD=", 5)) Sys_LeadUs = atoi(argv[i] + 5);   /* sonic16: frame lead, us (0 = off) */
			else if (!kwncmp(argv[i], "LSMARGIN=", 9)) Sys_LateMarginUs = atol(argv[i] + 9);   /* lag18: RTG late start margin, us (0 = off) */
#ifndef NO_VSYNCCUT
			else if (!kwncmp(argv[i], "VSYNCCUT=", 9)) vsynccut = atoi(argv[i] + 9) ? 1 : 0;   /* lag18: frames end at the CPC VSYNC (0 = as 1.7) */
#ifndef NO_JOYREREAD
			else if (!kwncmp(argv[i], "JOYREREAD=", 10)) joyreread = atoi(argv[i] + 10) ? 1 : 0;   /* 1.8: the stick again at the game's read (0 = once a frame) */
#endif
#endif
			else if (!kwncmp(argv[i], "REFRESH=", 8)) refresh = atoi(argv[i] + 8);
			else if (!kwncmp(argv[i], "JOYKEYS=", 8)) joykeys = atoi(argv[i] + 8);
			else if (!kwncmp(argv[i], "REMAP=", 6)) remap_parse(argv[i] + 6);
			else if (!kwcmp(argv[i], "CD32") || !kwcmp(argv[i], "PAD=CD32") || !kwcmp(argv[i], "PAD=1")) Sys_PadType = 1;
			else if (!kwcmp(argv[i], "PAD=0") || !kwcmp(argv[i], "PAD=STANDARD")) Sys_PadType = 0;
#ifndef NO_CD32KIT
			else if (!kwcmp(argv[i], "PAD=KTRL") || !kwcmp(argv[i], "PAD=CD32+") || !kwcmp(argv[i], "PAD=2")) Sys_PadType = 2;   /* the low clock */
#endif
#ifndef NO_PAD2
			else if (!kwncmp(argv[i], "PAD2=", 5)) { int k = Sys_ParsePad2(argv[i] + 5); if (k >= 0) Sys_Pad2Type = k; else Sys_Log("PAD2=%s: not NONE, JOYSTICK, CD32 or KTRL", argv[i] + 5); }
#endif
			else if (!kwncmp(argv[i], "SPEED=", 6)) { int k = Sys_ParseSpeed(argv[i] + 6); if (k >= 0) menu.speed = k; }
			else if (!kwncmp(argv[i], "VIDEO=", 6)) { int k = Sys_ParseVideo(argv[i] + 6); if (k >= 0) menu.video = k; }
			else if (!kwncmp(argv[i], "MODEL=", 6)) { int k = Sys_ParseModel(argv[i] + 6); if (k >= 0) menu.model = k; }
			else if (!kwncmp(argv[i], "DISKWRITE=", 10)) menu.diskwrite = atoi(argv[i] + 10) ? 1 : 0;
			else if (!kwncmp(argv[i], "FASTTAPE=", 9)) menu.fasttape = atoi(argv[i] + 9) ? 1 : 0;
			else if (!kwncmp(argv[i], "TAPESOUND=", 10)) menu.tapesound = atoi(argv[i] + 10) ? 1 : 0;
			else if (!kwcmp(argv[i], "TAPESOUND")) menu.tapesound = 1;
			else if (!kwncmp(argv[i], "AUTOTAPE=", 9)) menu.autotape = autotape_arg = atoi(argv[i] + 9) ? 1 : 0;   /* auto-start tapes (1.5) */
			else if (!kwcmp(argv[i], "AUTOTAPE")) menu.autotape = autotape_arg = 1;
#ifndef NO_AUTODISK
			else if (!kwncmp(argv[i], "AUTODISK=", 9)) menu.autodisk = autodisk_arg = atoi(argv[i] + 9) ? 1 : 0;   /* auto-start disks (2.3) */
			else if (!kwcmp(argv[i], "AUTODISK")) menu.autodisk = autodisk_arg = 1;
#endif
			else if (!kwncmp(argv[i], "HDMISOUND=", 10)) menu.hdmisound = atoi(argv[i] + 10) ? 1 : 0;
			else if (!kwcmp(argv[i], "HDMISOUND")) menu.hdmisound = 1;
#ifdef SOUNDMENU
			else if (!kwncmp(argv[i], "AHIMODE=", 8)) ahimode_word = argv[i] + 8;   /* Sound Output and AHI Mode: OFF | AUTO | $id */
			else if (!kwcmp(argv[i], "AHIMODE") && i + 1 < argc) ahimode_word = argv[++i];
#endif
#ifndef NO_USBPADS
			else if (!kwncmp(argv[i], "USBPADS=", 8)) menu.usbpads = atoi(argv[i] + 8) ? 1 : 0;   /* 2.1.1: lowlevel ports 2-3 */
			else if (!kwcmp(argv[i], "USBPADS")) menu.usbpads = 1;
#endif
#ifndef NO_BIGMENU
			else if (!kwncmp(argv[i], "BIGMENU=", 8)) { int k = Sys_ParseBigMenu(argv[i] + 8); if (k >= 0) Sys_BigMenu = k; }   /* the big RTG menu: 0 1 720 WIDE */
			else if (!kwcmp(argv[i], "BIGMENU")) Sys_BigMenu = 1;
#endif
			else if (!kwncmp(argv[i], "TONE=", 5)) { int k = Sys_ParseTone(argv[i] + 5); if (k >= 0) menu.tone = k; }   /* hdmifilt: Sound tone */
			else if (!kwcmp(argv[i], "RTG")) rtg = 1;                       /* RTG screen (pilot, 26 Oct 2026) */
			else if (!kwncmp(argv[i], "RTG=", 4)) rtg = atoi(argv[i] + 4) ? 1 : 0;
			else if (!kwcmp(argv[i], "RTGBLIT")) Sys_RtgBlit = 1;           /* diagnostic: off-screen bitmap + blit */
			else if (!kwcmp(argv[i], "RTGVBL")) Sys_RtgVblank = 1;          /* RTG: write at the display's vertical blank (27 Oct 2026) */
			else if (!kwncmp(argv[i], "RTGVBL=", 7)) Sys_RtgVblank = atoi(argv[i] + 7) ? 1 : 0;
			else if (!kwncmp(argv[i], "RTGLOCK=", 8)) rtglock = atoi(argv[i] + 8);   /* sonic16: 0 off, 1 with HDMI sound or no sound, 2 always */
			else if (!kwncmp(argv[i], "RTGBUF=", 7)) Sys_RtgBuffers = atoi(argv[i] + 7);   /* diagnostic: 3 = screen buffers */
			else if (!kwcmp(argv[i], "RTGGRAB")) Sys_RtgGrabOn = 1;         /* tests: SNAP also saves the RTG screen */
			else if (!kwncmp(argv[i], "SCANLINES=", 10)) { int k = Sys_ParseScan(argv[i] + 10); if (k >= 0) scan = k; }   /* RTG scanlines (1.2) */
			else if (!kwncmp(argv[i], "RTGDEPTH=", 9)) Sys_RtgDepth = atoi(argv[i] + 9);   /* tests: 8, 16 or 32 */
			else if (!kwncmp(argv[i], "SCANMODE=", 9)) { char *x = strchr(argv[i] + 9, 'x'); if (!x) x = strchr(argv[i] + 9, 'X'); Sys_RtgScanW = atoi(argv[i] + 9); Sys_RtgScanH = x ? atoi(x + 1) : 0; }   /* tests: the scanline mode size */
			else if (!kwncmp(argv[i], "TAPE=", 5)) { strncpy(menu.tape, argv[i] + 5, SYS_PATH - 1); media_given = 1; }
			else if (!kwncmp(argv[i], "LOADSTATE=", 10)) load_slot = atoi(argv[i] + 10);   /* tests: load the game's state n after Power ON */
			else if (!kwcmp(argv[i], "CHIPBENCH")) { Sys_ChipBench(); return 0; } else if (!kwcmp(argv[i], "HEARTBEAT")) { extern int Sys_HbLog; Sys_HbLog = 1; } else if (!kwcmp(argv[i], "NOBPU")) { extern int Sys_NoBpu; Sys_NoBpu = 1; } else if (!kwcmp(argv[i], "BENCH")) {
				/* machine timings to the Shell and PROGDIR:bench.txt, then exit */
				FILE *bf = fopen("PROGDIR:bench.txt", "w");
				Sys_Bench(stdout);
				if (bf) { Sys_Bench(bf); fclose(bf); }
				return 0;
			}
			else if (!kwncmp(argv[i], "KEYS=", 5)) { if (KeyScript_Load(argv[i] + 5) >= 0) script_on = 1; }
			else if (!kwncmp(argv[i], "SNAPDIR=", 8)) strncpy(snapdir, argv[i] + 8, SYS_PATH - 1);
			else if (!kwcmp(argv[i], "HIRES")) hires = 1;
			else if (!kwcmp(argv[i], "TALL")) tall = 1;
			else if (!kwcmp(argv[i], "WIDE")) wide = 1;
			else if (!kwcmp(argv[i], "MENU")) want_menu = 1;
#ifdef MENUTEST
			else if (!kwncmp(argv[i], "MENUTEST=", 9)) { extern const char *Sys_MenuTest; Sys_MenuTest = argv[i] + 9; }
#endif
			else if (!kwncmp(argv[i], "HELPAFTER=", 10)) help_after = atol(argv[i] + 10);
			else if (!kwncmp(argv[i], "HELPEVERY=", 10)) help_after = help_every = atol(argv[i] + 10);
			else if (!kwncmp(argv[i], "P=", 2)) ;
#ifndef NO_LUPA
			else if (!kwcmp(argv[i], "AGA")) rtg = 0;                        /* Lupa contract (15 Nov 2026) */
			else if (!kwcmp(argv[i], "ONEGAME")) onegame = 1;
			else if (!kwncmp(argv[i], "PROFILE=", 8)) ;                      /* read before the start */
			else if (!kwcmp(argv[i], "PROFILE") && i + 1 < argc) i++;
			else if (!kwncmp(argv[i], "PREFS=", 6)) ;
			else if (!kwcmp(argv[i], "PREFS") && i + 1 < argc) i++;
#ifndef NO_RTGMODE
			else if (!kwncmp(argv[i], "RTGMODE=", 8)) rtgmode_word = argv[i] + 8;   /* the RTG play mode (issue #2) */
			else if (!kwcmp(argv[i], "RTGMODE") && i + 1 < argc) rtgmode_word = argv[++i];
#else
			else if (!kwncmp(argv[i], "RTGMODE=", 8)) Sys_Log("RTGMODE= not supported yet: the automatic mode");
			else if (!kwcmp(argv[i], "RTGMODE") && i + 1 < argc) { i++; Sys_Log("RTGMODE not supported yet: the automatic mode"); }
#endif
#endif
#ifndef NO_MEDIADIRS
			else if (!kwncmp(argv[i], "CARTDIR=", 8)) Sys_SetMediaDir(0, argv[i] + 8);   /* 2.3: where the requesters open first */
			else if (!kwncmp(argv[i], "DISKDIR=", 8)) Sys_SetMediaDir(1, argv[i] + 8);
			else if (!kwncmp(argv[i], "TAPEDIR=", 8)) Sys_SetMediaDir(2, argv[i] + 8);
#endif
			else if (has_ext(argv[i], ".cpr")) { strncpy(menu.cart, argv[i], SYS_PATH - 1); media_given = 1; }
			else if (has_ext(argv[i], ".dsk")) { if (!ndisk) menu.diskb[0] = 0; strncpy(ndisk++ ? menu.diskb : menu.diska, argv[i], SYS_PATH - 1); media_given = 1; }
			else if (has_ext(argv[i], ".sna")) { sna = argv[i]; media_given = 1; }
			else if (has_ext(argv[i], ".cdt")) { strncpy(menu.tape, argv[i], SYS_PATH - 1); media_given = 1; }
		}
	}
#ifndef NO_LUPA
	if (rtg < 0 && !prefs_rtg_seen) {      /* no word, ToolType or prefs line: ENV:AmiEmu/Display (AUTO: RTG if there is a board) */
		int d = Sys_EnvDisplay();
		if (d == 2) d = Sys_RtgAvailable() ? 1 : 0;
		if (d >= 0) { rtg = d; Sys_Log("display from ENV:AmiEmu/Display: %s", d ? "RTG" : "AGA"); }
	}
	if (profile < 0 || profile == 2) { rc = 5; Sys_Log("profile: %s, Arnold has one profile (rc 5)", profile == 2 ? "030" : "not a profile word"); }
	if (onegame) Sys_Log("ONEGAME: Help quits");
#endif
	Sys_Log("prefs '%s': sound %d hires %d skip %d refresh %d model %s video %s speed %s cart '%s' fasttape %d tapesound %d", menu.prefs, menu.sound, menu.hires, skip_max, refresh,
		Sys_ModelNames[menu.model], Sys_VideoNames[menu.video], Sys_SpeedNames[menu.speed], menu.cart, menu.fasttape, menu.tapesound);
	Sys_VideoMode = menu.video;
#ifndef NO_RTGMODE
	Sys_RtgModeStart(rtgmode_word);   /* the word, then the prefs' rtgmode=, then automatic */
#endif
#ifdef SOUNDMENU
	sound_start(ahimode_word);        /* AHIMODE, then HDMISOUND, then the prefs */
#endif
	if (script_on) Sys_MakeDir(snapdir);
	if (nosound) menu.sound = 0;
	if (hires) menu.hires = 1;
	if (tall) menu.tall = 1;
	if (wide) menu.wide = 1;
	if (rtg >= 0) menu.rtg = rtg;
	if (scan >= 0) menu.scan = scan;
	global_sound = menu.sound; global_hires = menu.hires; global_joykeys = joykeys;
	global_tall = menu.tall; global_wide = menu.wide; global_rtg = menu.rtg; strcpy(global_remap, remap_str); global_diskwrite = menu.diskwrite;
	global_fasttape = menu.fasttape; global_tapesound = menu.tapesound; global_scan = menu.scan; global_autotape = menu.autotape;
#ifndef NO_AUTODISK
	global_autodisk = menu.autodisk;
#endif
	if (!CPCEmulation_CheckEndianness()) { Sys_MenuError("Endianness check failed"); return 10; }
	CPC_Initialise();
	/* the test-mode label's colour: an entry the core leaves alone */
	{ extern void Render_MarkPaletteEntryForHostUse(int); Render_MarkPaletteEntryForHostUse(SYS_OSD_PEN); }
	if (Sys_AllLines || Sys_SafeFlip || Sys_PalAll) Sys_Osd = 1;   /* diagnostics always show their label */
	CPCEmulation_InitialiseDefaultSetup();
	Sys_Log("core initialised");
	CPC_SetFrameSkip(0);
	CPC_SkipNextFrameHook = skip_hook;

	action = want_menu ? SYS_MENU_QUIT : SYS_MENU_POWER;
#ifndef NO_LUPA
	if (!want_menu && !power_on()) { if (onegame) { rc = 10; goto lupa_exit; } want_menu = 1; }   /* the requester was on Workbench */
#else
	if (!want_menu && !power_on()) want_menu = 1;
#endif
	if (!want_menu && sna && load_media("snapshot", sna, &data, &len)) {
		/* an Arnold save state resumes exactly; any other .sna loads as before (upstream, lossy) */
		char msg[300];
		int r;
		if (state_buf) free(state_buf);
		state_buf = data; state_len = len;
#ifndef NO_STARTSTATE
		/* an Arnold state holds the picture and its draw position, so it is loaded once the emulation
		 * screen is up, like the menu's Load state. Before that there is no render buffer, and it was
		 * refused ("The state is damaged (render position)"). Checked here: a state this machine
		 * can't take is refused below, on Workbench, as before. */
		if (SaveState_Check(state_buf, state_len, msg, sizeof msg) == 1) {
			strncpy(state_file, sna, sizeof state_file - 1);
			pending_load = STATE_FILE;
		} else {
#endif
		r = SaveState_Load(state_buf, state_len, msg, sizeof msg, NULL);
		if (r != SAVESTATE_REFUSED) TapeAuto_Stop();   /* the snapshot is the machine now (its own host data is not applied here) */
		Sys_Log("snapshot '%s': %s", sna, r == SAVESTATE_EXACT ? "Arnold save state, exact" : r == SAVESTATE_PLAIN ? "plain, loaded the upstream way" : msg);
		if (r == SAVESTATE_REFUSED) { char e[360]; sprintf(e, "Snapshot not loaded:\n%.300s", msg); Sys_MenuError(e); }
#ifndef NO_STARTSTATE
		}
#endif
	}
	if (!want_menu && load_slot > 0) {   /* LOADSTATE=n: the game's state n, straight away (tests) */
#ifndef NO_STARTSTATE
		char msg[300];
		int there = state_read(load_slot);
		pending_load = 0;   /* a .sna given as well: this one wins (state_buf is its file now) */
		if (there && SaveState_Check(state_buf, state_len, msg, sizeof msg) == 1) pending_load = load_slot;   /* once the screen is up, as above */
		else if (there && load_state(load_slot)) ;
#else
		if (state_read(load_slot) && load_state(load_slot)) ;
#endif
		else Sys_Log("state: LOADSTATE=%d: %s", load_slot, state_note);
	}

	for (;;) {
		if (want_menu) {
			flush_disks("menu");   /* Help: what the game saved goes to the file now */
			{ extern unsigned long Sys_AudioIrqs(void); Sys_Log("menu (audio interrupts so far %lu)", Sys_AudioIrqs()); }
			menu.skip = skip_max; menu.refresh = refresh; menu.joykeys = joykeys; menu.pad = Sys_PadType;
#ifndef NO_PAD2
			menu.pad2 = Sys_Pad2Type;
#endif
			strcpy(menu.remap, remap_str);
			tape_pos();
			state_labels();
			if (state_note[0] && !menu.status[0]) { strncpy(menu.status, state_note, sizeof menu.status - 1); menu.status[sizeof menu.status - 1] = 0; }
			state_note[0] = 0;
			if (Sys_RtgStatus[0]) { if (!menu.status[0]) strncpy(menu.status, Sys_RtgStatus, sizeof menu.status - 1); Sys_RtgStatus[0] = 0; }   /* RTG fell back to AGA */
#ifdef SOUNDMENU
			if (snd_report) { snd_report = 0; if (!menu.status[0]) sound_report(); }   /* "Sound: AHI: <mode>" / "Sound: Paula (...)" */
#endif
			action = Sys_Menu(&menu);
			if (strcmp(menu.remap, remap_str)) remap_parse(menu.remap);   /* key map editor / preset */
			skip_max = menu.skip; refresh = menu.refresh > 0 ? menu.refresh : 1; joykeys = menu.joykeys; Sys_PadType = menu.pad;
#ifndef NO_PAD2
			Sys_Pad2Type = menu.pad2;
#endif
			Sys_VideoMode = menu.video;
#ifndef NO_USBPADS
			Sys_UsbPads = menu.usbpads;
#endif
			{ extern unsigned long Sys_AudioIrqs(void); Sys_Log("menu action %d (audio interrupts so far %lu)", action, Sys_AudioIrqs()); }
			/* on an RTG menu, Save Prefs / Save for game / Forget / Screenshot keep its screen up (the next menu opens in front of it) */
			if (action != SYS_MENU_POWER && action != SYS_MENU_RESET && action != SYS_MENU_CONTINUE
#ifdef NO_LOADSTAY
			 && action != SYS_MENU_LOADSTATE
#endif
			 && !(Sys_MenuOnRtg() && (action == SYS_MENU_SAVE || action == SYS_MENU_SAVEGAME || action == SYS_MENU_FORGETGAME || action == SYS_MENU_SHOT || action == SYS_MENU_SAVESTATE
#ifndef NO_LOADSTAY
			  || action == SYS_MENU_LOADSTATE
#endif
			 ))) Sys_MenuClose();
			if (action == SYS_MENU_QUIT) break;
			if (!menu.game_prefs) { strcpy(global_remap, remap_str); global_sound = menu.sound; global_hires = menu.hires; global_joykeys = joykeys; global_tall = menu.tall; global_wide = menu.wide; global_rtg = menu.rtg; global_diskwrite = menu.diskwrite; global_fasttape = menu.fasttape; global_tapesound = menu.tapesound; global_scan = menu.scan; global_autotape = menu.autotape;
#ifndef NO_AUTODISK
				global_autodisk = menu.autodisk;
#endif
			}
			if (action == SYS_MENU_SAVE) { int gs = menu.sound, gh = menu.hires, gt = menu.tall, gw = menu.wide, gr = menu.rtg; if (menu.game_prefs) { menu.sound = global_sound; menu.hires = global_hires; menu.tall = global_tall; menu.wide = global_wide; menu.rtg = global_rtg; } else global_joykeys = joykeys; prefs_save(); menu.sound = gs; menu.hires = gh; menu.tall = gt; menu.wide = gw; menu.rtg = gr; continue; }
			if (action == SYS_MENU_SAVEGAME) { game_prefs_save(); continue; }
			if (action == SYS_MENU_FORGETGAME) { game_prefs_forget(); continue; }
#ifndef NO_LOADSTAY
			if (action == SYS_MENU_SHOT && menu_loaded) { strcpy(menu.status, "Screenshot: Continue first (a state was just loaded)."); continue; }
#endif
			if (action == SYS_MENU_SHOT) { screenshot(); continue; }
			if (action == SYS_MENU_SAVESTATE) { save_state(menu.state_slot); continue; }
			if (action == SYS_MENU_LOADSTATE) {
#ifndef NO_LOADSTAY
				/* checked first (nothing changes), then loaded here; the menu stays and Continue plays it
				 * (z00p, 25 Dec 2026), as after Help: opening the screen sets the renderer up again */
#else
				/* checked first (nothing changes), loaded once the emulation screen is up:
				 * opening it resets the renderer, which the state then sets as it was */
#endif
				if (!menu.can_continue) { strcpy(state_note, "Load state: Power ON the game first."); continue; }
				if (!state_check(menu.state_slot)) {
					/* the reason can be long (which disk, which cartridge): a requester */
					Sys_MenuError(state_note);
					state_note[0] = 0;
					continue;
				}
#ifndef NO_LOADSTAY
				if (!load_state(menu.state_slot)) {   /* checked, so this is rare: the machine is as it was */
					Sys_MenuError(state_note);
					state_note[0] = 0;
					continue;
				}
				/* the drives and the deck as the state has them, not as last chosen in the menu:
				 * a disk or tape chosen from now on goes in at Continue */
				strcpy(menu.diska, disk_in[0]); strcpy(menu.diskb, disk_in[1]); strcpy(menu.tape, tape_in);
				menu.tape_rewind = 0;
				menu_loaded = 1;
				sprintf(menu.status, "Loaded state %d: Continue plays it.", menu.state_slot);
				state_note[0] = 0;
				continue;
#else
				pending_load = menu.state_slot;
#endif
			}
			if (action == SYS_MENU_POWER && !power_on()) continue;
			if (action == SYS_MENU_RESET) { if (!menu.can_continue && !power_on()) continue; CPC_Reset(); }
			if (action == SYS_MENU_CONTINUE || action == SYS_MENU_RESET) { apply_disks(); apply_tape(0); }   /* disk swap, tape change or rewind */
			if (action == SYS_MENU_RESET) { if (tape_in[0] && TapeImage_GetCurrentBlock() == 0) tape_autostart("reset"); else TapeAuto_Stop(); }   /* a tape at its start loads again */
#ifndef NO_AUTODISK
			if (action == SYS_MENU_RESET) disk_autostart("reset");   /* and a disk runs again */
#endif
		}
#ifndef NO_LUPA
		{ int ok = open_emulation(); Sys_MenuClose(); if (!ok && onegame) { rc = 20; break; } if (!ok) { want_menu = 1; pending_load = 0; continue; } }
#else
		{ int ok = open_emulation(); Sys_MenuClose(); if (!ok) { want_menu = 1; pending_load = 0; continue; } }
#endif
#ifndef NO_USBPADS
		{ static int said = -1; Sys_UsbPads = menu.usbpads; if (said != Sys_UsbPads) { said = Sys_UsbPads; Sys_Log("joystick: USB pads (lowlevel ports 2-3) %s", Sys_UsbPads ? "on" : "off"); } }
#endif
#ifndef NO_VSYNCCUT
		{ static int said; CPC_AudioFrameHook = vsynccut ? audio_frame : NULL; if (!said++) Sys_Log("frame end: %s", vsynccut ? "at the CPC VSYNC" : "fixed (as 1.7)"); }
#ifndef NO_JOYREREAD
		{ static int said; CPC_JoyReadHook = joyreread ? joy_reread : NULL; if (!said++) Sys_Log("joystick: %s", joyreread ? JR_LOGTXT : "read once a frame (as 1.7)"); }
#endif   /* before a state load: its sound grid phase needs the hook */
#endif
		if (pending_load) {
			int slot = pending_load;
			pending_load = 0;
			if (!load_state(slot)) {   /* checked, so this is rare: the machine is as it was */
#ifndef NO_STARTSTATE
				if (slot == STATE_FILE) {
					Sys_AudioPause(); Sys_CloseDisplay(); display_open = 0;
					Sys_MenuError(state_note);
					state_note[0] = 0;
#ifndef NO_LUPA
					if (onegame) { rc = 10; break; }
#endif
					want_menu = 1; continue;
				}
#endif
				Sys_CloseDisplay(); display_open = 0; want_menu = 1; continue;
			}
		}
		menu.can_continue = 1;
#ifndef NO_LOADSTAY
		menu_loaded = 0;
#endif
		Sys_Log("running");
		CPCEmulation_Run();                 /* returns when Help is pressed (or a script QUIT) */
		/* save state hotkeys: done here, between two frames, and the game goes on */
		while (hk_request && !script_quit) {
			int r = hk_request;
			hk_request = 0;
			if (Sys_Poll()) break;          /* Help as well: the menu */
			Sys_AudioPause();
			{
				/* a short message over the picture for about 2 s (amiga_sys.c) */
				int s = r & 0xff;
				char t[40];
				if (r & 0x100) {
					flush_disks("load state");
					if (!state_read(s)) sprintf(t, "No state %d", s);
					else if (!load_state(s)) sprintf(t, "Refused: %s", state_why());
					else sprintf(t, "Loaded %d", s);
				}
				else if (save_state(s)) sprintf(t, "Saved %d", s);
				else sprintf(t, "Not saved: %s", state_why());
				Sys_OsdMessage(t);
			}
			CPCEmulation_Run();
		}
		hk_request = 0;
		Sys_Log("stopped after %lu frames", Sys_Millis() / 20);
#ifdef SOUNDMENU
		snd_report = 1;
#endif
		Sys_AudioPause();
		if (Sys_RtgActive && !script_quit) Sys_MenuOpenedHook = release_emulation_display;   /* RTG: closed once the menu is up */
		else { Sys_CloseDisplay(); display_open = 0; }
		if (script_quit) {
			char name[SYS_PATH + 8]; FILE *d;
			flush_disks("exit");   /* before "done": a test runner may stop the machine then */
			sprintf(name, "%s/done", snapdir);
			d = fopen(name, "w");
			if (d) { fprintf(d, "frames=%ld\n", script_frame); perf_report(d); fclose(d); }
			perf_report(stdout);
			break;
		}
#ifndef NO_LUPA
		if (onegame) break;               /* Lupa: Help leaves to Workbench (changed disks are written below) */
#endif
		want_menu = 1;
	}
#ifndef NO_LUPA
lupa_exit:
	if (Sys_RtgDead && rc < 5) rc = 5;    /* RTG was asked for and AGA was used */
	Sys_Log("return code %d", rc);
#endif
	flush_disks("exit");
	if (audio_open) Sys_AudioClose();
	if (display_open) Sys_CloseDisplay();
#if !defined(NO_BIGMENU) && !defined(NO_FONTLEFT)
	{   /* the big menu's fonts freed while the log is open: one still open somewhere is logged */
		extern void Big_FreeFonts(void);
		Sys_MenuClose();
		Big_FreeFonts();
	}
#endif
	Sys_Log("exit");
	Sys_LogClose();
#ifndef NO_LUPA
	return rc;
#else
	return 0;
#endif
}

#ifdef SOUNDMENU
/* ---- the Sound menu (13 Dec 2026): at the end of the file, so the functions above keep their PGO
 * profile numbering ---- */
/* At start, after the prefs: the AHIMODE word / ToolType (OFF, AUTO or a mode ID) wins, then HDMISOUND
 * (2.2's: 1 = AHI in the HDMI mode, 0 = Paula), then the prefs. A mode that is gone: the saved mode,
 * then the default. */
static void sound_start(const char *word)
{
	int o;
	unsigned long id = 0;
	if (word) {
		if (Sys_ParseAhiMode(word, &o, &id)) { menu.ahiout = o; if (o) menu.ahimode = id; }
		else Sys_Log("AHIMODE=%s: not OFF, AUTO or a mode ID ($001A0000)", word);
	}
	else if (menu.hdmisound >= 0) { menu.ahiout = menu.hdmisound; if (menu.hdmisound) menu.ahimode = SYS_AHI_HDMI; }
	menu.hdmisound = 0;
	if (menu.ahiout && menu.ahimode && Sys_AhiAllowed() && Sys_AhiModeName(menu.ahimode, NULL, 0) == 0) {
		unsigned long was = menu.ahimode;
		menu.ahimode = prefs_ahimode && prefs_ahimode != was && Sys_AhiModeName(prefs_ahimode, NULL, 0) > 0 ? prefs_ahimode : 0;
		Sys_Log("sound: AHI mode %08lx is gone: %08lx (%s)", was, menu.ahimode, menu.ahimode ? "the saved mode" : "the default");
	}
	Sys_Log("sound: output %s, AHI mode %08lx%s", menu.ahiout ? "AHI" : "Paula", menu.ahimode,
		menu.ahiout && !Sys_AhiAllowed() ? " (AHI needs a 68040 or 68060: Paula)" : "");
}

/* the menu after a game, when Sound Output is AHI: what the sound played on */
static void sound_report(void)
{
	static const char *const why[] = { "the AHI mode didn't open", "no ahi.device", "the AHI mode didn't open",
		"AHI stopped, Paula took over", "AHI mode too slow: pick a low latency mode" };
	if (!menu.sound || !menu.ahiout) return;
	if (!Sys_AhiAllowed()) strcpy(menu.status, "Sound: Paula (AHI needs a 68040 or 68060)");
	else if (Sys_AudioAhiOn() && !(menu.rtg && !Sys_RtgDead) && Sys_AhiIsHdmi(menu.ahimode)) strcpy(menu.status, SYS_AHI_AGA_TEXT);
	else if (Sys_AudioAhiOn()) sprintf(menu.status, "Sound: AHI: %.60s", Sys_AudioAhiName);
	else {
		sprintf(menu.status, "Sound: Paula (%s)", why[Sys_AudioWhy >= 0 && Sys_AudioWhy <= SYS_SND_SLOW ? Sys_AudioWhy : 0]);
		menu.ahifail = 1;
	}
	Sys_Log("%s", menu.status);
}
#endif

#ifndef NO_STATEID
/* 2.6 (24 Dec 2026): games whose files have the same name (Disk1.dsk) have their own states. The name carries the
 * CRC-32 of the file the machine was powered on with; of a disk that a game has written to, the untouched original's
 * (<disk>.bak, as Games.db does), so the id never changes. The game's name is cut to 15 characters: 30 in all, what
 * an FFS disk keeps. A slot without such a file still shows and loads the state that 2.5 or older saved there; a new
 * one is saved beside it, never over it. No id (the file can't be read): the old name. */
static unsigned long state_id;
static int state_id_ok;
static void state_ident(const char *m)
{
	char bak[SYS_PATH + 8];
	FILE *f;
	state_id_ok = 0;
	if (!m[0]) return;
	sprintf(bak, "%.*s.bak", SYS_PATH - 1, m);
	f = strcmp(m, menu.diska) ? NULL : fopen(bak, "rb");
	if (f) { fclose(f); state_id_ok = GameDB_CrcFile(bak, &state_id); }
	if (!state_id_ok) state_id_ok = GameDB_CrcFile(m, &state_id);
}
static void state_path(int slot, char *out)
{
	if (state_id_ok) sprintf(out, "PROGDIR:States/%.15s.%08lX.%d.sna", state_game, state_id, slot);
	else state_oldpath(slot, out);
}
static void state_find(int slot, char *out)
{
	FILE *f;
	state_path(slot, out);
	f = fopen(out, "rb");
	if (f) fclose(f); else state_oldpath(slot, out);
}
#endif
