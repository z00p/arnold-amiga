/* Arnold on AmigaOS: the menu screen (GadTools), styled after the OS 3.2 prefs
 * editors. 17 Oct 2026 (z00p): the settings live in pull-down menus (Options,
 * Controls, Display) and the window keeps what changes from game to game.
 * 19 Oct 2026 (z00p's A1200 in NTSC): reworked to fit a 200-line screen
 * without scrolling: header with the logo and a Settings group of editable
 * cycle gadgets (Model, Video mode, Game speed, as in AmiMSX), the Media
 * group, a one-line summary of the other settings, the Power ON / Reset /
 * Continue / Exit row and the status line. The per-game buttons, Keyboard and
 * Screenshot are in the Project menu. The screen opens in the chosen video
 * mode at that mode's nominal height (PAL 256, NTSC 200); the layout is the
 * same on both. Help in the emulation brings it up; Continue goes back.
 * OS side only: no Arnold headers (see amiga_sys.h). */
#include <exec/types.h>
#include <exec/memory.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <intuition/gadgetclass.h>
#include <libraries/gadtools.h>
#include <libraries/asl.h>
#include <graphics/modeid.h>
#include <graphics/displayinfo.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <stdio.h>
#include <string.h>
#include "amiga_sys.h"
#include "amiga_logo.h"
#include "keymaplogic.h"
#include "amiga_bigmenu.h"

struct Library *GadToolsBase, *AslBase;
int Sys_MenuKeyLog;   /* host sets it with KEYLOG: raw keys seen by the menu go to PROGDIR:menukeys.log */
static FILE *mkeylog;

enum { G_CART, G_CARTLOAD, G_CARTEJECT, G_DISKA, G_DISKALOAD, G_DISKAEJECT,
       G_DISKB, G_DISKBLOAD, G_DISKBEJECT,
       G_TAPE, G_TAPELOAD, G_TAPEEJECT, G_TAPEREW,
       G_POWER, G_RESET, G_CONTINUE, G_QUIT, G_MODEL, G_VIDEO, G_SPEED,
#ifndef NO_BIGMENU
       G_SCAN, G_SKIP, G_REFRESH, G_JOY, G_PAD,   /* the big menu's groups (28 Nov 2026; Sound and Screen gone 30 Nov) */
#ifndef NO_PAD2
       G_PAD2,       /* Control: Pad 2, Amiga port 1 (30 Nov 2026) */
#endif
#ifndef NO_RTGMODE
       G_RTGMODE,    /* Screen and Sound: the RTG play mode (29 Nov 2026) */
#endif
#endif
       G_COUNT };

/* menu item ids (nm_UserData) */
enum { M_NONE, M_LOADCART, M_LOADA, M_LOADB, M_EJECTALL, M_KEYS, M_SHOT, M_SAVE, M_SAVEGAME, M_FORGETGAME, M_QUIT,
       M_SOUND, M_HIRES, M_SKIP0, M_SKIP1, M_SKIP2, M_SKIP3, M_SKIP5, M_REF1, M_REF2, M_REF3, M_REF4,
       M_JOY0, M_JOY1, M_JOY2, M_JOY3, M_PAD0, M_PAD1,
#ifndef NO_CD32KIT
       M_PAD2,
#endif
       M_SPEED50, M_SPEEDDISP,
       M_VIDAUTO, M_VIDPAL, M_VIDNTSC, M_TALL, M_WIDE, M_DISKWRITE, M_MODEL464, M_MODEL664, M_MODEL6128, M_MODELPLUS, M_MODELGX,
       M_LOADTAPE, M_REWIND, M_FASTTAPE, M_TAPESOUND, M_KEYEDIT, M_KEYMAPSUB, M_RTG,
       M_SCAN0, M_SCAN1, M_SCAN2, M_SCAN3, M_SCAN4, M_SCAN5, M_SCAN6,
       M_SSAVE1, M_SSAVE2, M_SSAVE3, M_SSAVE4, M_SLOAD1, M_SLOAD2, M_SLOAD3, M_SLOAD4,   /* save states (1.4) */
       M_AUTOTAPE,   /* auto-start tapes (1.5) */
#ifndef NO_AUTODISK
       M_AUTODISK,   /* auto-start disks (2.3) */
#endif
       M_HDMISOUND,  /* HDMI sound through AHI (RTG screen) */
       M_TONE0, M_TONE1, M_TONE2,   /* Sound tone, Paula and HDMI (hdmifilt) */
#ifndef NO_USBPADS
       M_USBPADS,    /* USB pads: lowlevel ports 2-3 (2.1.1) */
#endif
#ifndef NO_RTGMODE
       M_RTGMODESUB, M_RTGPICK, M_RTGAUTO,   /* Display > RTG mode: Pick mode... / Automatic (29 Nov 2026, issue #2) */
#endif
#ifndef NO_PAD2
       M_P2_0, M_P2_1, M_P2_2, M_P2_3,   /* Controls > Pad in port 1: None / Joystick / CD32 pad / KTRL CD32+ (30 Nov 2026) */
#endif
#ifdef SOUNDMENU
       M_OUTPAULA, M_OUTAHI, M_AHIMODESUB, M_AHIINFO, M_AHIPICK, M_AHIAUTO,   /* Sound > Sound Output, AHI Mode (13 Dec 2026) */
#endif
       M_PRESET0 };   /* M_PRESET0 last: the presets follow it */
#define MAXPRESETS 12   /* menu entries for KeyMap_Presets (keymaplogic.c) */
#define MENU_REOPEN (-2)   /* menu_pick: the video mode changed, open the screen again */

/* Pens of the 16-colour menu screen (16 Oct 2026, styled after the OS 3.2
 * prefs editors at z00p's request): the classic grey / black / white / blue
 * Workbench look with black text, 3D bevels and a blue active title bar.
 * Pens 8-15 are the GX4000 picture in the logo (amiga_logo.c). */
enum { P_BG = 0, P_BLACK, P_WHITE, P_BLUE, P_RED, P_DARK, P_LIGHT, P_DBLUE };
static ULONG menupal[2 + 16 * 3] = { 16 << 16,
	0xAAAAAAAA, 0xAAAAAAAA, 0xAAAAAAAA,   /* 0 grey: background */
	0x00000000, 0x00000000, 0x00000000,   /* 1 black: text, shadows */
	0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF,   /* 2 white: shine, highlighted text */
	0x66666666, 0x88888888, 0xBBBBBBBB,   /* 3 blue: active title bar, selections */
	0xDDDDDDDD, 0x22222222, 0x22222222,   /* 4 red: the logo's stripe */
	0x77777777, 0x77777777, 0x77777777,   /* 5 dark grey */
	0xCCCCCCCC, 0xCCCCCCCC, 0xCCCCCCCC,   /* 6 light grey */
	0x33333333, 0x55555555, 0x88888888,   /* 7 dark blue */
	0 };
/* DrawInfo pens as the 3.x defaults: black text, white shine, blue fill */
static UWORD menupens[] = { 0, 1, 1, 2, 1, 3, 1, 0, 2, 1, 2, 1, (UWORD)~0 };

static struct Screen *mscr;
static struct Window *mwin;
static struct Gadget *glist, *gad[G_COUNT];
static struct Menu *menustrip;
static APTR vi;
static struct TextAttr topaz8 = { (STRPTR)"topaz.font", 8, 0, 0 };
static char wintitle[96];
static const int skip_values[] = { 0, 1, 2, 3, 5 };
static const char *skip_short[] = { "off", "1", "2", "3", "5" };
static const char *refresh_short[] = { "all", "1/2", "1/3", "1/4" };
static const char *joykey_short[] = { "off", "cursors", "QAOP", "cursors X" };
#ifndef NO_CD32KIT
static const char *pad_short[] = { "normal", "CD32", "CD32+" };
#define PAD_IX(m) ((m)->pad >= 0 && (m)->pad <= 2 ? (m)->pad : 0)
#else
static const char *pad_short[] = { "normal", "CD32" };
#define PAD_IX(m) ((m)->pad ? 1 : 0)
#endif
#ifndef NO_PAD2
#define PAD2_IX(m) ((m)->pad2 > 0 && (m)->pad2 < SYS_PAD2_TYPES ? (m)->pad2 : 0)
#endif
/* the cycle gadgets' choices (NULL-terminated for GadTools) */
static STRPTR model_labels[] = { (STRPTR)"CPC 464", (STRPTR)"CPC 664", (STRPTR)"CPC 6128", (STRPTR)"CPC 6128 Plus", (STRPTR)"GX4000", NULL };
static STRPTR video_labels[] = { (STRPTR)"Auto (as Workbench)", (STRPTR)"PAL", (STRPTR)"NTSC", NULL };
static STRPTR speed_labels[] = { (STRPTR)"50 Hz (correct)", (STRPTR)"Follow display", NULL };
#ifndef NO_BIGMENU
/* the big menu's groups: the pull-downs' choices in their order (each does what its menu item does) */
static STRPTR big_scan_labels[] = { (STRPTR)"Off", (STRPTR)"Hard 25%", (STRPTR)"Hard 50%", (STRPTR)"Hard 75%",
	(STRPTR)"Blended light", (STRPTR)"Blended", (STRPTR)"Blended strong", NULL };
static STRPTR big_skip_labels[] = { (STRPTR)"Off", (STRPTR)"Up to 1", (STRPTR)"Up to 2", (STRPTR)"Up to 3", (STRPTR)"Up to 5", NULL };
static STRPTR big_refresh_labels[] = { (STRPTR)"Every frame", (STRPTR)"1 frame in 2", (STRPTR)"1 frame in 3", (STRPTR)"1 frame in 4", NULL };
/* Joy keys in words (30 Nov 2026: the Control group is wider now) */
static STRPTR big_joy_labels[] = { (STRPTR)"Off", (STRPTR)"Cursors + Z/X", (STRPTR)"QAOP + Space/M", (STRPTR)"Cursors + X/Z", NULL };
#ifndef NO_RTGMODE
/* the RTG play mode, as AmiPCEngine's Display gadget: the mode ("RTG 960x540" / "Automatic"), Pick mode..., Automatic */
static STRPTR big_mode_labels[] = { (STRPTR)Sys_RtgModeText, (STRPTR)"Pick mode...", (STRPTR)"Automatic", NULL };
#endif
/* Control: Pad 1 (the pad in port 2) and Pad 2 (port 1; None = the mouse, port 1 untouched) */
#ifndef NO_CD32KIT
static STRPTR big_pad_labels[] = { (STRPTR)"Joystick", (STRPTR)"CD32 pad", (STRPTR)"KTRL CD32+", NULL };
#else
static STRPTR big_pad_labels[] = { (STRPTR)"Joystick", (STRPTR)"CD32 pad", NULL };
#endif
#ifndef NO_PAD2
static STRPTR big_pad2_labels[] = { (STRPTR)"None (mouse)", (STRPTR)"Joystick", (STRPTR)"CD32 pad", (STRPTR)"KTRL CD32+", NULL };
#endif
#endif

/* The pull-down menus. Checked items are set from the settings before
 * CreateMenus; the sub-items of a radio group exclude each other. */
#define X(i) (~(1UL << (i)))
static struct NewMenu nm[] = {
	{ NM_TITLE, (STRPTR)"Project", NULL, 0, 0, NULL },
	{ NM_ITEM, (STRPTR)"Load cartridge...", (STRPTR)"C", 0, 0, (APTR)M_LOADCART },
	{ NM_ITEM, (STRPTR)"Load disk A...", (STRPTR)"A", 0, 0, (APTR)M_LOADA },
	{ NM_ITEM, (STRPTR)"Load disk B...", (STRPTR)"B", 0, 0, (APTR)M_LOADB },
	{ NM_ITEM, (STRPTR)"Load tape...", (STRPTR)"T", 0, 0, (APTR)M_LOADTAPE },
	{ NM_ITEM, (STRPTR)"Rewind tape", (STRPTR)"W", 0, 0, (APTR)M_REWIND },
	{ NM_ITEM, (STRPTR)"Eject all", NULL, 0, 0, (APTR)M_EJECTALL },
	{ NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
	{ NM_ITEM, (STRPTR)"Keyboard map...", (STRPTR)"K", 0, 0, (APTR)M_KEYS },
	{ NM_ITEM, (STRPTR)"Screenshot", (STRPTR)"X", 0, 0, (APTR)M_SHOT },
	{ NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
	/* save states (1.4, 28 Oct 2026): PROGDIR:States/<game>.<slot>.sna; the slot labels come from the host */
	{ NM_ITEM, (STRPTR)"Save state", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Slot 1", NULL, 0, 0, (APTR)M_SSAVE1 },
	{ NM_SUB, (STRPTR)"Slot 2", NULL, 0, 0, (APTR)M_SSAVE2 },
	{ NM_SUB, (STRPTR)"Slot 3", NULL, 0, 0, (APTR)M_SSAVE3 },
	{ NM_SUB, (STRPTR)"Slot 4", NULL, 0, 0, (APTR)M_SSAVE4 },
	{ NM_ITEM, (STRPTR)"Load state", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Slot 1", NULL, 0, 0, (APTR)M_SLOAD1 },
	{ NM_SUB, (STRPTR)"Slot 2", NULL, 0, 0, (APTR)M_SLOAD2 },
	{ NM_SUB, (STRPTR)"Slot 3", NULL, 0, 0, (APTR)M_SLOAD3 },
	{ NM_SUB, (STRPTR)"Slot 4", NULL, 0, 0, (APTR)M_SLOAD4 },
	{ NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
	{ NM_ITEM, (STRPTR)"Save Prefs", (STRPTR)"S", 0, 0, (APTR)M_SAVE },
	{ NM_ITEM, (STRPTR)"Save for game", (STRPTR)"G", 0, 0, (APTR)M_SAVEGAME },
	{ NM_ITEM, (STRPTR)"Forget for game", NULL, 0, 0, (APTR)M_FORGETGAME },
	{ NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
	{ NM_ITEM, (STRPTR)"Quit", (STRPTR)"Q", 0, 0, (APTR)M_QUIT },
	{ NM_TITLE, (STRPTR)"Options", NULL, 0, 0, NULL },
	{ NM_ITEM, (STRPTR)"CPC model (on Power ON)", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"CPC 464", NULL, CHECKIT, X(0), (APTR)M_MODEL464 },
	{ NM_SUB, (STRPTR)"CPC 664", NULL, CHECKIT, X(1), (APTR)M_MODEL664 },
	{ NM_SUB, (STRPTR)"CPC 6128", NULL, CHECKIT, X(2), (APTR)M_MODEL6128 },
	{ NM_SUB, (STRPTR)"CPC 6128 Plus", NULL, CHECKIT, X(3), (APTR)M_MODELPLUS },
	{ NM_SUB, (STRPTR)"GX4000", NULL, CHECKIT, X(4), (APTR)M_MODELGX },
	{ NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
#ifndef SOUNDMENU   /* the Sound menu has them */
	{ NM_ITEM, (STRPTR)"Sound", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_SOUND },
	{ NM_ITEM, (STRPTR)"HDMI sound (RTG screen)", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_HDMISOUND },
	{ NM_ITEM, (STRPTR)"Sound tone", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Bright (unfiltered)", NULL, CHECKIT, X(0), (APTR)M_TONE0 },
	{ NM_SUB, (STRPTR)"Soft (4.5 kHz)", NULL, CHECKIT, X(1), (APTR)M_TONE1 },
	{ NM_SUB, (STRPTR)"Warm (3.3 kHz, A1200 filter)", NULL, CHECKIT, X(2), (APTR)M_TONE2 },
#endif
#ifndef SOUNDMENU   /* with the Sound menu: in Display (z00p, 14 Dec 2026) */
	{ NM_ITEM, (STRPTR)"Hires screen", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_HIRES },
#endif
	{ NM_ITEM, (STRPTR)"Write disks back", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_DISKWRITE },
	{ NM_ITEM, (STRPTR)"Fast tape loading", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_FASTTAPE },
	{ NM_ITEM, (STRPTR)"Tape loading sound", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_TAPESOUND },
	{ NM_ITEM, (STRPTR)"Auto-start tapes", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_AUTOTAPE },
#ifndef NO_AUTODISK
	{ NM_ITEM, (STRPTR)"Auto-start disks", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_AUTODISK },
#endif
#ifndef SOUNDMENU   /* with the Sound menu: in Display */
	{ NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
	{ NM_ITEM, (STRPTR)"Frame skip", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Off", NULL, CHECKIT, X(0), (APTR)M_SKIP0 },
	{ NM_SUB, (STRPTR)"Up to 1", NULL, CHECKIT, X(1), (APTR)M_SKIP1 },
	{ NM_SUB, (STRPTR)"Up to 2", NULL, CHECKIT, X(2), (APTR)M_SKIP2 },
	{ NM_SUB, (STRPTR)"Up to 3", NULL, CHECKIT, X(3), (APTR)M_SKIP3 },
	{ NM_SUB, (STRPTR)"Up to 5", NULL, CHECKIT, X(4), (APTR)M_SKIP5 },
	{ NM_ITEM, (STRPTR)"Refresh", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Every frame", NULL, CHECKIT, X(0), (APTR)M_REF1 },
	{ NM_SUB, (STRPTR)"1 frame in 2", NULL, CHECKIT, X(1), (APTR)M_REF2 },
	{ NM_SUB, (STRPTR)"1 frame in 3", NULL, CHECKIT, X(2), (APTR)M_REF3 },
	{ NM_SUB, (STRPTR)"1 frame in 4", NULL, CHECKIT, X(3), (APTR)M_REF4 },
#endif
#ifdef SOUNDMENU
	/* the Sound menu (13 Dec 2026, labels and order as AmiMSX 6.1's, after Options, before Controls): Arnold's
	 * own sound items first (Sound On and Sound tone, moved here from Options), then Sound Output and AHI Mode;
	 * the HDMI sound item is folded into Sound Output AHI (HDMISOUND / hdmisound= = AHI in mode 001F0012) */
	{ NM_TITLE, (STRPTR)"Sound", NULL, 0, 0, NULL },
	{ NM_ITEM, (STRPTR)"Sound On", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_SOUND },
	{ NM_ITEM, (STRPTR)"Sound tone", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Bright (unfiltered)", NULL, CHECKIT, X(0), (APTR)M_TONE0 },
	{ NM_SUB, (STRPTR)"Soft (4.5 kHz)", NULL, CHECKIT, X(1), (APTR)M_TONE1 },
	{ NM_SUB, (STRPTR)"Warm (3.3 kHz, A1200 filter)", NULL, CHECKIT, X(2), (APTR)M_TONE2 },
	{ NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
	{ NM_ITEM, (STRPTR)"Sound Output", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Paula", NULL, CHECKIT, X(0), (APTR)M_OUTPAULA },
	{ NM_SUB, (STRPTR)"AHI", NULL, CHECKIT, X(1), (APTR)M_OUTAHI },   /* make_menus: greyed below a 68040 */
	{ NM_ITEM, (STRPTR)"AHI Mode", NULL, 0, 0, (APTR)M_AHIMODESUB },   /* make_menus: greyed with Sound Output Paula */
	{ NM_SUB, (STRPTR)"AHI default", NULL, 0, 0, (APTR)M_AHIINFO },    /* make_menus: the mode, not selectable */
	{ NM_SUB, NM_BARLABEL, NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Pick AHI Mode...", NULL, 0, 0, (APTR)M_AHIPICK },
	{ NM_SUB, (STRPTR)"Automatic", NULL, 0, 0, (APTR)M_AHIAUTO },
#endif
	{ NM_TITLE, (STRPTR)"Controls", NULL, 0, 0, NULL },
	{ NM_ITEM, (STRPTR)"Keyboard as joystick", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Off", NULL, CHECKIT, X(0), (APTR)M_JOY0 },
	{ NM_SUB, (STRPTR)"Cursors + Z fire / X fire 2", NULL, CHECKIT, X(1), (APTR)M_JOY1 },
	{ NM_SUB, (STRPTR)"Q A O P + Space fire / M fire 2", NULL, CHECKIT, X(2), (APTR)M_JOY2 },
	{ NM_SUB, (STRPTR)"Cursors + X fire / Z fire 2", NULL, CHECKIT, X(3), (APTR)M_JOY3 },
#if !defined(NO_PAD2) && !defined(NO_PORTNAMES)
	{ NM_ITEM, (STRPTR)"Joy port", NULL, 0, 0, NULL },   /* 2.3: named as on the A1200's case (joystick / mouse), not by number */
#elif !defined(NO_PAD2)
	{ NM_ITEM, (STRPTR)"Pad 1 (port 2)", NULL, 0, 0, NULL },
#else
	{ NM_ITEM, (STRPTR)"Pad in port 2", NULL, 0, 0, NULL },
#endif
	{ NM_SUB, (STRPTR)"Normal joystick / 2-button pad", NULL, CHECKIT, X(0), (APTR)M_PAD0 },
	{ NM_SUB, (STRPTR)"CD32 pad", NULL, CHECKIT, X(1), (APTR)M_PAD1 },
#ifndef NO_CD32KIT
	{ NM_SUB, (STRPTR)"KTRL CD32+ (try if buttons flicker)", NULL, CHECKIT, X(2), (APTR)M_PAD2 },
#endif
#ifndef NO_PAD2
#ifndef NO_PORTNAMES
	{ NM_ITEM, (STRPTR)"Mouse port", NULL, 0, 0, NULL },   /* Amiga port 1 = CPC joystick 2 */
	{ NM_SUB, (STRPTR)"None (left to the mouse)", NULL, CHECKIT, X(0), (APTR)M_P2_0 },
#else
	{ NM_ITEM, (STRPTR)"Pad 2 (port 1)", NULL, 0, 0, NULL },   /* 30 Nov 2026: Amiga port 1 = CPC joystick 2 */
	{ NM_SUB, (STRPTR)"None (port 1 is the mouse)", NULL, CHECKIT, X(0), (APTR)M_P2_0 },
#endif
	{ NM_SUB, (STRPTR)"Normal joystick / 2-button pad", NULL, CHECKIT, X(1), (APTR)M_P2_1 },
	{ NM_SUB, (STRPTR)"CD32 pad", NULL, CHECKIT, X(2), (APTR)M_P2_2 },
	{ NM_SUB, (STRPTR)"KTRL CD32+ (try if buttons flicker)", NULL, CHECKIT, X(3), (APTR)M_P2_3 },
#endif
#ifndef NO_USBPADS
	{ NM_ITEM, (STRPTR)"USB pads (lowlevel ports 2-3)", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_USBPADS },
#endif
	{ NM_ITEM, (STRPTR)"Key map", NULL, 0, 0, (APTR)M_KEYMAPSUB },   /* sub-items: the presets, added by build_menu_table */
	{ NM_ITEM, (STRPTR)"Edit key map...", (STRPTR)"E", 0, 0, (APTR)M_KEYEDIT },
	{ NM_TITLE, (STRPTR)"Display", NULL, 0, 0, NULL },
	{ NM_ITEM, (STRPTR)"Video mode", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Auto (as Workbench)", NULL, CHECKIT, X(0), (APTR)M_VIDAUTO },
	{ NM_SUB, (STRPTR)"PAL", NULL, CHECKIT, X(1), (APTR)M_VIDPAL },
	{ NM_SUB, (STRPTR)"NTSC", NULL, CHECKIT, X(2), (APTR)M_VIDNTSC },
	{ NM_ITEM, (STRPTR)"Full height (all 272 lines)", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_TALL },
	{ NM_ITEM, (STRPTR)"Wide (all 384 columns)", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_WIDE },
#ifdef SOUNDMENU   /* the picture settings together (z00p, 14 Dec 2026): moved here from Options, named for what it is for */
	{ NM_ITEM, (STRPTR)"Sharp 80-column text (hires)", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)M_HIRES },
#endif
#ifndef SOUNDMENU   /* the screen is the icon's choice (AGA / RTG presets): no switch in the menu (z00p, 14 Dec 2026) */
	{ NM_ITEM, (STRPTR)"RTG screen", (STRPTR)"D", CHECKIT | MENUTOGGLE, 0, (APTR)M_RTG },
#endif
#ifndef NO_RTGMODE
	{ NM_ITEM, (STRPTR)"RTG mode", NULL, 0, 0, (APTR)M_RTGMODESUB },   /* make_menus: "RTG mode: RTG 960x540", ghosted on the AGA screen */
	{ NM_SUB, (STRPTR)"Pick mode...", NULL, 0, 0, (APTR)M_RTGPICK },
	{ NM_SUB, (STRPTR)"Automatic", NULL, 0, 0, (APTR)M_RTGAUTO },
#endif
	{ NM_ITEM, (STRPTR)"RTG scanlines", NULL, 0, 0, NULL },   /* 1.2: SYS_SCAN_* in menu order; the key N in the menu picks the next one */
	{ NM_SUB, (STRPTR)"Off (sharp 1x picture)", NULL, CHECKIT, X(0), (APTR)M_SCAN0 },
	{ NM_SUB, (STRPTR)"Hard 25%", NULL, CHECKIT, X(1), (APTR)M_SCAN1 },
	{ NM_SUB, (STRPTR)"Hard 50%", NULL, CHECKIT, X(2), (APTR)M_SCAN2 },
	{ NM_SUB, (STRPTR)"Hard 75%", NULL, CHECKIT, X(3), (APTR)M_SCAN3 },
	{ NM_SUB, (STRPTR)"Blended light", NULL, CHECKIT, X(4), (APTR)M_SCAN4 },
	{ NM_SUB, (STRPTR)"Blended", NULL, CHECKIT, X(5), (APTR)M_SCAN5 },
	{ NM_SUB, (STRPTR)"Blended strong", NULL, CHECKIT, X(6), (APTR)M_SCAN6 },
	{ NM_ITEM, (STRPTR)"Game speed", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"50 Hz (correct)", NULL, CHECKIT, X(0), (APTR)M_SPEED50 },
	{ NM_SUB, (STRPTR)"Follow display (NTSC: 20% fast)", NULL, CHECKIT, X(1), (APTR)M_SPEEDDISP },
#ifdef SOUNDMENU
	{ NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
	{ NM_ITEM, (STRPTR)"Frame skip", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Off", NULL, CHECKIT, X(0), (APTR)M_SKIP0 },
	{ NM_SUB, (STRPTR)"Up to 1", NULL, CHECKIT, X(1), (APTR)M_SKIP1 },
	{ NM_SUB, (STRPTR)"Up to 2", NULL, CHECKIT, X(2), (APTR)M_SKIP2 },
	{ NM_SUB, (STRPTR)"Up to 3", NULL, CHECKIT, X(3), (APTR)M_SKIP3 },
	{ NM_SUB, (STRPTR)"Up to 5", NULL, CHECKIT, X(4), (APTR)M_SKIP5 },
	{ NM_ITEM, (STRPTR)"Refresh", NULL, 0, 0, NULL },
	{ NM_SUB, (STRPTR)"Every frame", NULL, CHECKIT, X(0), (APTR)M_REF1 },
	{ NM_SUB, (STRPTR)"1 frame in 2", NULL, CHECKIT, X(1), (APTR)M_REF2 },
	{ NM_SUB, (STRPTR)"1 frame in 3", NULL, CHECKIT, X(2), (APTR)M_REF3 },
	{ NM_SUB, (STRPTR)"1 frame in 4", NULL, CHECKIT, X(3), (APTR)M_REF4 },
#endif
	{ NM_END, NULL, NULL, 0, 0, NULL }
};
#undef X
/* the table CreateMenus gets: nm with the Key map presets (keymaplogic.c) expanded under "Key map" */
static struct NewMenu nmx[sizeof nm / sizeof nm[0] + MAXPRESETS];
static void build_menu_table(void)
{
	int i, j = 0, k, np = KeyMap_NPresets();
	if (np > MAXPRESETS) np = MAXPRESETS;
	for (i = 0; i < (int)(sizeof nm / sizeof nm[0]); i++) {
		nmx[j++] = nm[i];
		if ((int)(ULONG)nm[i].nm_UserData == M_KEYMAPSUB && nm[i].nm_Type == NM_ITEM)
			for (k = 0; k < np; k++) {
				struct NewMenu *e = &nmx[j++];
				e->nm_Type = NM_SUB; e->nm_Label = (STRPTR)KeyMap_Presets[k].label; e->nm_CommKey = NULL;
				e->nm_Flags = CHECKIT; e->nm_MutualExclude = ~(1UL << k); e->nm_UserData = (APTR)(M_PRESET0 + k);
			}
	}
}

/* Layout. Everything is in the window interior: OX/OY are its offsets from
 * the window corner (the borders and title bar), set before the gadgets.
 * Vertical positions come from the font height FH (topaz 8): gadgets are
 * GH = FH + 5 high, rows ROW = GH + 2 apart, and a group's first row starts
 * FH + 1 below its frame line (under the title). With topaz 8 the window
 * ends on line 188 of the screen, so it fits a 200-line NTSC screen. */
static int OX, OY;
static int FH, GH, ROW;
static int y_head, y_media, y_sum, y_buttons, y_status, inner_h;

static void layout(void)
{
	FH = topaz8.ta_YSize;
	GH = FH + 5;
	ROW = GH + 2;
	y_head = FH / 2;                         /* header: logo panel and the Settings group */
	y_media = y_head + 3 * ROW + FH + 4;     /* Media group frame */
	y_sum = y_media + 4 * ROW + FH + 4;      /* summary text line (top); the Media group has 4 rows since the Tape row (24 Oct 2026) */
	y_buttons = y_sum + FH + 3;              /* Power ON / Reset / Continue / Exit */
	y_status = y_buttons + GH + 1 + 3;       /* status field (gaps 1 line tighter each: ends on screen line 199) */
	inner_h = y_status + FH + 4 + 2;
}
#ifndef NO_BIGMENU
/* The big menu (28 Nov 2026), laid out like AmiGameBoy's big menu: on top the logo and a credits
 * panel; two columns under them, both ending on the same line; the buttons and the status line along
 * the bottom. Layout 640 x 218 (fits 720 in its 4:3 middle: about 222 is the most).
 * 30 Nov 2026 (z00p's A1200 test of the 29 Nov layout): left = Machine (Model, Speed) then Media; right
 * = Screen Options (Mode, Scanlines, Skip, Refresh: Video, Screen and Sound are in the pull-downs only)
 * then a wider Control group (Pad 1 = the pad in port 2, Pad 2 = port 1, Joy keys), as AmiMasterGear's
 * Screen Options over its Joy-Control. The right column has the most rows (7): its rows are GH + 1
 * apart; the left column's six rows are spread to end on the same line. */
#define BIG_LW 360                            /* the left column: x 12..372 */
#define BIG_RX 380                            /* the right column: x 380..628 */
#if !defined(NO_PORTNAMES) && !defined(NO_PAD2)
#define BIG_RGX (BIG_RX + 8 + 11 * 8 + 6)     /* its cycle gadgets: right of "Mouse port:" (2.3), to 620 */
#else
#define BIG_RGX (BIG_RX + 8 + 10 * 8 + 6)     /* its cycle gadgets: right of "Scanlines:", to 620 */
#endif
#define BIG_MGX (12 + 8 + 10 * 8 + 6)         /* the left column's gadgets: right of "Cartridge:" */
#define BIG_LX1 (12 + BIG_LW - 8)             /* where they end */
#ifndef NO_RTGMODE
#define BIG_SROWS 4                           /* Screen Options: Mode, Scanlines, Skip, Refresh */
#else
#define BIG_SROWS 3
#endif
#ifndef NO_PAD2
#define BIG_CROWS 3                           /* Control: Pad 1, Pad 2, Joy keys */
#else
#define BIG_CROWS 2
#endif
static int y_ctl, y_end, big_rstep, big_lstep, y_mach;
static void big_layout(void)
{
	y_mach = y_head + 52 + 4;                   /* both columns: under the logo and credits (their bevels end y_head + 52) */
	big_rstep = GH + 1;
	y_ctl = y_mach + BIG_SROWS * big_rstep + FH + 3 + 3;   /* the Control group, under Screen Options */
	y_end = y_ctl + BIG_CROWS * big_rstep + FH + 3;        /* where both columns end */
	big_lstep = (y_end - y_mach - 2 * (FH + 3) - 3) / 6;  /* the left column's six rows spread over the same height */
	if (big_lstep < ROW) big_lstep = ROW;
	y_media = y_mach + 2 * big_lstep + FH + 3 + 3;         /* Media, under Machine */
	y_buttons = y_end + 4;
	y_status = y_buttons + GH + 1 + 3;
	inner_h = y_status + FH + 4 + 2;
}
#endif

static void text_at(int x, int y, int pen, const char *t)
{
	struct RastPort *rp = mwin->RPort;
	SetAPen(rp, pen); SetBPen(rp, P_BG); SetDrMd(rp, JAM2);
	Move(rp, OX + BX(x), OY + BYB(y)); Text(rp, (STRPTR)t, strlen(t));
}

/* a group: an etched (ridge) frame with its title on the top line, as the
 * OS 3.2 prefs editors draw them */
static void box(int x, int y, int w, int h, const char *title)
{
	DrawBevelBox(mwin->RPort, OX + BX(x), OY + BY(y), BX(w), BY(h), GT_VisualInfo, (ULONG)vi, GTBB_FrameType, BBFT_RIDGE, TAG_DONE);
	if (title) text_at(x + 10, y + 3, P_BLACK, title);
}

/* a label right-aligned to the gadget that starts at x, on the gadget's text line */
static void label(int x, int gy, const char *t)
{
#ifndef NO_BIGMENU
	/* the text's width is in screen pixels: placed here, not through text_at */
	struct RastPort *rp = mwin->RPort;
	SetAPen(rp, P_BLACK); SetBPen(rp, P_BG); SetDrMd(rp, JAM2);
	Move(rp, OX + BX(x - 6) - TextLength(rp, (STRPTR)t, strlen(t)), OY + BYB(gy + (GH - FH) / 2 + TXB(rp)));
	Text(rp, (STRPTR)t, strlen(t));
#else
	text_at(x - 6 - TextLength(mwin->RPort, (STRPTR)t, strlen(t)), gy + (GH - FH) / 2 + mwin->RPort->TxBaseline, P_BLACK, t);
#endif
}

static void status(const char *t)
{
	struct RastPort *rp = mwin->RPort;
	int w, base = y_status + 2 + TXB(rp);
	char line[80];
	strncpy(line, t, 76); line[76] = 0;      /* 76 characters fit the field */
#ifdef SOUNDMENU
	{   /* 14 Dec 2026: 76 characters of topaz 8 are 608 pixels, past the cleared 600 (the field's end), so a
	     * long line (the AHI mode names) left its last letters behind the next, shorter one: cut by width */
#ifndef NO_BIGMENU
		int fit = BX(600);
#else
		int fit = 600;
#endif
		int n = strlen(line);
		while (n > 0 && TextLength(rp, (STRPTR)line, n) > fit) n--;
		line[n] = 0;
	}
#endif
	text_at(20, base, P_BLACK, line);
	w = TextLength(rp, (STRPTR)line, strlen(line));
#ifndef NO_BIGMENU
	if (w < BX(600)) { SetAPen(rp, P_BG); RectFill(rp, OX + BX(20) + w, OY + BY(y_status + 2), OX + BX(621) - 1, OY + BY(y_status + FH + 2) - 1); }
#else
	if (w < 600) { SetAPen(rp, P_BG); RectFill(rp, OX + 20 + w, OY + y_status + 2, OX + 620, OY + y_status + FH + 1); }
#endif
}

static void logo(int x, int y)
{
	struct RastPort *rp = mwin->RPort;
	int i;
#ifndef NO_BIGMENU
	if (Big_On) {   /* the black fills the bevel's inside (its lines are 1 pixel) */
		int x0 = OX + BX(x), y0 = OY + BY(y), n;
		const unsigned short (*big)[4] = Big_Logo(&n);
		SetAPen(rp, P_BLACK);
		RectFill(rp, OX + BX(x - 2) + 2, OY + BY(y - 2) + 1, OX + BX(x + 302) - 3, OY + BY(y + 50) - 2);
#ifndef NO_WIDEMENU
		x0 += (BX(300) - FXN(300)) / 2;   /* drawn at the 4:3 area's scale: centred in a wider place */
#endif
		if (big)   /* redrawn sharp at this scale (amiga_bigdata.c): runs in screen pixels */
			for (i = 0; i < n; i++) {
				SetAPen(rp, big[i][0]);
				RectFill(rp, x0 + BX(2) + big[i][1], y0 + BY(2) + big[i][2], x0 + BX(2) + big[i][1] + big[i][3] - 1, y0 + BY(2) + big[i][2]);
			}
		else   /* every run a Big_SX x Big_SY block */
		for (i = 0; i < Arnold_LogoRuns; i++) {
			const unsigned short *r = Arnold_Logo[i];
			SetAPen(rp, r[0]);
#ifndef NO_WIDEMENU
			RectFill(rp, x0 + BX(2) + FXN(r[1]), y0 + BY(2 + r[2]), x0 + BX(2) + FXN(r[1] + r[3]) - 1, y0 + BY(3 + r[2]) - 1);
#else
			RectFill(rp, x0 + BX(2 + r[1]), y0 + BY(2 + r[2]), x0 + BX(2 + r[1] + r[3]) - 1, y0 + BY(3 + r[2]) - 1);
#endif
		}
		DrawBevelBox(rp, OX + BX(x - 2), OY + BY(y - 2), BX(304), BY(52), GT_VisualInfo, (ULONG)vi, GTBB_Recessed, TRUE, TAG_DONE);
		return;
	}
#endif
	x += OX; y += OY;
	SetAPen(rp, P_BLACK);
	RectFill(rp, x, y - 1, x + 299, y + 48);   /* meets the bevel: rows y-2 and y+49 */
	for (i = 0; i < Arnold_LogoRuns; i++) {
		const unsigned short *r = Arnold_Logo[i];
		SetAPen(rp, r[0]);
		RectFill(rp, x + 2 + r[1], y + 2 + r[2], x + 2 + r[1] + r[3] - 1, y + 2 + r[2]);
	}
	DrawBevelBox(rp, x - 2, y - 2, 304, 52, GT_VisualInfo, (ULONG)vi, GTBB_Recessed, TRUE, TAG_DONE);
}

static int skip_index(int v) { int i; for (i = 4; i > 0; i--) if (v >= skip_values[i]) return i; return 0; }
static int refresh_index(int v) { return v > 1 ? (v > 4 ? 3 : v - 1) : 0; }
static int model_of(struct SysMenu *m) { return m->model >= 0 && m->model < SYS_MODELS ? m->model : SYS_MODEL_PLUS; }
static int video_of(struct SysMenu *m) { return m->video >= 0 && m->video <= 2 ? m->video : 0; }

/* the one-line summary of the settings that live in the pull-downs (padded
 * so a shorter line wipes a longer one) */
static void draw_settings(struct SysMenu *m)
{
	char l[96], mid[96], comp[96], out[96];
	int n, jk = m->joykeys >= 0 && m->joykeys <= 3 ? m->joykeys : 0, rf = refresh_index(m->refresh);
	static const char *const scan_short[SYS_SCANS] = { "RTG", "RTG+25", "RTG+50", "RTG+75", "RTG+bl-", "RTG+bl", "RTG+bl+" };
#ifndef NO_BIGMENU
	if (Big_On) {   /* the groups' gadgets follow the pull-downs */
#ifndef NO_PAD2
#define BIG_NSYNC 8
		static const int ids[BIG_NSYNC] = { G_MODEL, G_SPEED, G_SCAN, G_SKIP, G_REFRESH, G_JOY, G_PAD, G_PAD2 };
#else
#define BIG_NSYNC 7
		static const int ids[BIG_NSYNC] = { G_MODEL, G_SPEED, G_SCAN, G_SKIP, G_REFRESH, G_JOY, G_PAD };
#endif
		int v[BIG_NSYNC];
		v[0] = model_of(m); v[1] = m->speed ? 1 : 0;
		v[2] = m->scan > 0 && m->scan < SYS_SCANS ? m->scan : 0; v[3] = skip_index(m->skip); v[4] = rf; v[5] = jk; v[6] = PAD_IX(m);
#ifndef NO_PAD2
		v[7] = PAD2_IX(m);
#endif
		for (n = 0; n < BIG_NSYNC; n++) if (gad[ids[n]]) GT_SetGadgetAttrs(gad[ids[n]], mwin, NULL, GTCY_Active, v[n], TAG_DONE);
		return;
	}
#endif
#ifdef SOUNDMENU   /* hires named for what it is for (z00p, 14 Dec 2026) */
	const char *scrn = m->hires ? "80-col" : m->rtg ? scan_short[m->scan > 0 && m->scan < SYS_SCANS ? m->scan : 0] : "normal";
#else
	const char *scrn = m->rtg ? (m->hires ? "RTG-hi" : scan_short[m->scan > 0 && m->scan < SYS_SCANS ? m->scan : 0]) : (m->hires ? "hires" : "lores");
#endif
#ifdef SOUNDMENU
	const char *snd = !m->sound ? "off" : (m->ahiout && Sys_AhiAllowed() && !m->ahifail ? "AHI" : "Paula");   /* AHI if it can run and the mode opened */
#else
	const char *snd = !m->sound ? "off" : (m->hdmisound && m->rtg && !m->hdmifail ? "HDMI" : "Paula");   /* HDMI only on the RTG screen, and if the driver opened */
#endif
	sprintf(l, "Sound %s  Screen %s  Skip %s  Refresh %s  Joykeys %s  Pad %s",
		snd, scrn, skip_short[skip_index(m->skip)],
		refresh_short[rf], joykey_short[jk], pad_short[PAD_IX(m)]);
	sprintf(mid, "Sound %s  Screen %s  Skip %s  Ref %s  Joy %s  Pad %s",
		snd, scrn, skip_short[skip_index(m->skip)],
		refresh_short[rf], joykey_short[jk], pad_short[PAD_IX(m)]);
	sprintf(comp, "Snd %s Scr %s Skip %s Ref %s Joy %s Pad %s",
		snd, scrn, skip_short[skip_index(m->skip)],
		refresh_short[rf], joykey_short[jk], pad_short[PAD_IX(m)]);
	KeyMap_FitLine(out, 74, l, mid, comp, m->remap);   /* 74 chars: the window ends at 8 px per char from x 20 */   /* adds "Keys: RShift=M" (or "Keys: 3 remapped") */
	for (n = strlen(out); n < 74; n++) out[n] = ' ';
	out[n] = 0;
	text_at(20, y_sum + TXB(mwin->RPort), P_BLACK, out);
}

#ifndef NO_BIGMENU
/* the big screen: darker sides left and right of the 4:3 middle (1080 and 720; the Wide layout fills the width) */
static void sides(void)
{
	int mw = mscr->Height * 4 / 3;
	if (Big_On && BX(640) <= mw && mw < mscr->Width) Big_Sides(mscr, (mscr->Width - mw) / 2, mw);   /* only round a layout inside the middle */
}
#endif

/* Requester titles (3 Dec 2026, z00p): with the type filter they name every type the filter takes */
#ifndef NO_TYPEFILTER
#define TITLE_DISKA "Disk for drive A (.dsk .edsk .dif)"
#define TITLE_DISKB "Disk for drive B (.dsk .edsk .dif)"
#define TITLE_TAPE "Insert tape (.cdt .tzx)"
#else
#define TITLE_DISKA "Disk for drive A (.dsk)"
#define TITLE_DISKB "Disk for drive B (.dsk)"
#define TITLE_TAPE "Insert tape (.cdt)"
#endif

#if !defined(NO_TYPEFILTER) || !defined(NO_MEDIADIRS)
/* 2.3 (1 Dec 2026, z00p): the requesters by media kind (0 cartridge, 1 disk, 2 tape).
 * NO_TYPEFILTER: Insert cartridge lists only cartridges, the disk requesters only disk images, Insert
 * tape only tapes (drawers always), matched without case. The core takes a file by its contents, so
 * every format it reads is in: cartridges .cpr; disks .dsk (standard and extended) and .edsk / .dif;
 * tapes .cdt and .tzx (the same TZX format).
 * NO_PATTERNGAD (2 Dec 2026, z00p: a "show all files" choice): the filter is ASL's Pattern gadget
 * (ASLFR_DoPatterns, ASLFR_InitialPattern), so #? there lists everything; each open starts from the
 * filter again (an edited pattern isn't kept). Defined: a fixed filter (ASLFR_AcceptPattern), no gadget.
 * NO_MEDIADIRS: the first time a requester opens (no file of that kind chosen yet, the cartridge still
 * the system cartridge, system.cpr), it opens in its own drawer: CARTDIR= / DISKDIR= / TAPEDIR= (ToolType,
 * Shell word or prefs line), else PROGDIR:carts, PROGDIR:disks, PROGDIR:tapes (empty drawers in the
 * release), else PROGDIR: when that drawer isn't there. After that, the drawer of the file chosen, as
 * before (kept by Save Prefs with the file's path), and after an Eject the drawer last picked from. */
#define ASK_FILE(t, b, k) ask_file(t, b, k)
#ifndef NO_MEDIADIRS
char Sys_MediaDir[SYS_MEDIAKINDS][SYS_PATH];   /* CARTDIR= DISKDIR= TAPEDIR= ("" = the default drawer) */
static char last_dir[SYS_MEDIAKINDS][SYS_PATH];   /* the drawer of the last file picked, per kind (this session) */
static const char *const media_dir_default[SYS_MEDIAKINDS] = { "PROGDIR:carts", "PROGDIR:disks", "PROGDIR:tapes" };
const char *const Sys_MediaDirWords[SYS_MEDIAKINDS] = { "CARTDIR", "DISKDIR", "TAPEDIR" };
void Sys_SetMediaDir(int kind, const char *v)
{
	char *d = Sys_MediaDir[kind];
	d[0] = 0;
	if (!v || !*v) return;
	if (!strchr(v, ':')) strcpy(d, "PROGDIR:");   /* "carts/Top80": in Arnold's drawer, whatever the current one */
	strncat(d, v, SYS_PATH - 1 - strlen(d));
}
static int dir_exists(const char *d)
{
	BPTR l = Lock((STRPTR)d, SHARED_LOCK);
	if (!l) return 0;
	UnLock(l);
	return 1;
}
#endif
static int ask_file(const char *title, char *buf, int kind)
{
	struct FileRequester *fr;
	char drawer[SYS_PATH], *p;
	int ok = 0;
#ifndef NO_TYPEFILTER
	static const char *const pat[SYS_MEDIAKINDS] = { "#?.cpr", "#?.(dsk|edsk|dif)", "#?.(cdt|tzx)" };
#ifdef NO_PATTERNGAD
	char parsed[64];
	int haspat = ParsePatternNoCase((STRPTR)pat[kind], (STRPTR)parsed, sizeof parsed) == 1;
#endif
#endif
	STRPTR initfile = FilePart((STRPTR)buf);
	strcpy(drawer, buf);
	p = (char *)PathPart((STRPTR)drawer); *p = 0;
#ifndef NO_MEDIADIRS
	if (!buf[0] || (kind == 0 && !Stricmp(FilePart((STRPTR)buf), (STRPTR)"system.cpr"))) {   /* nothing of this kind chosen yet (the system cartridge, wherever) */
		initfile = (STRPTR)"";   /* not system.cpr in another drawer (OK would give a file that isn't there) */
		if (last_dir[kind][0]) strcpy(drawer, last_dir[kind]);
		else {
			strcpy(drawer, Sys_MediaDir[kind][0] ? Sys_MediaDir[kind] : media_dir_default[kind]);
			if (!dir_exists(drawer)) { Sys_Log("menu: %s '%s' not found, PROGDIR: used", Sys_MediaDirWords[kind], drawer); strcpy(drawer, "PROGDIR:"); }
		}
	}
	Sys_Log("menu: %s requester opens in '%s'", Sys_MediaDirWords[kind], drawer);
#endif
	fr = AllocAslRequestTags(ASL_FileRequest,
		ASLFR_TitleText, (ULONG)title, ASLFR_Window, (ULONG)mwin, ASLFR_Screen, (ULONG)mscr,   /* on the menu's own screen (RTG or AGA) */
		ASLFR_InitialDrawer, (ULONG)drawer, ASLFR_InitialFile, (ULONG)initfile,
#ifndef NO_TYPEFILTER
#ifndef NO_PATTERNGAD
		ASLFR_DoPatterns, TRUE, ASLFR_InitialPattern, (ULONG)pat[kind],   /* the Pattern gadget: #? shows every file; the filter again at each open */
#else
		haspat ? ASLFR_AcceptPattern : TAG_IGNORE, (ULONG)parsed,
#endif
#endif
		ASLFR_RejectIcons, TRUE, TAG_DONE);
	if (!fr) return 0;
	if (AslRequest(fr, NULL) && fr->fr_File[0]) {
		strncpy(buf, fr->fr_Drawer, SYS_PATH - 1); buf[SYS_PATH - 1] = 0;
		if (AddPart((STRPTR)buf, fr->fr_File, SYS_PATH)) ok = 1;
#ifndef NO_MEDIADIRS
		strncpy(last_dir[kind], fr->fr_Drawer, SYS_PATH - 1); last_dir[kind][SYS_PATH - 1] = 0;
#endif
	}
	FreeAslRequest(fr);
#ifndef NO_BIGMENU
	sides();   /* the requester may have covered them */
#endif
	return ok;
}
#else
#define ASK_FILE(t, b, k) ask_file(t, b)
/* ASL file requester; writes the full path into buf (SYS_PATH). 1 if chosen. */
static int ask_file(const char *title, char *buf)
{
	struct FileRequester *fr;
	char drawer[SYS_PATH], *p;
	int ok = 0;
	strcpy(drawer, buf);
	p = (char *)PathPart((STRPTR)drawer); *p = 0;
	fr = AllocAslRequestTags(ASL_FileRequest,
		ASLFR_TitleText, (ULONG)title, ASLFR_Window, (ULONG)mwin, ASLFR_Screen, (ULONG)mscr,   /* on the menu's own screen (RTG or AGA) */
		ASLFR_InitialDrawer, (ULONG)drawer, ASLFR_InitialFile, (ULONG)FilePart((STRPTR)buf),
		ASLFR_RejectIcons, TRUE, TAG_DONE);
	if (!fr) return 0;
	if (AslRequest(fr, NULL) && fr->fr_File[0]) {
		strncpy(buf, fr->fr_Drawer, SYS_PATH - 1); buf[SYS_PATH - 1] = 0;
		if (AddPart((STRPTR)buf, fr->fr_File, SYS_PATH)) ok = 1;
	}
	FreeAslRequest(fr);
#ifndef NO_BIGMENU
	sides();   /* the requester may have covered them */
#endif
	return ok;
}
#endif

#if !defined(NO_BIGMENU) && !defined(NO_WIDEMENU) && (!defined(NO_WIDELABEL) || !defined(NO_WIDEEXT))
/* the big menu fills the whole width of a widescreen mode (wider across than the 4:3 area) */
#define BIG_WIDE (Big_On && Big_SX * Big_FDX != Big_FX * Big_DX)
#endif
#if !defined(NO_BIGMENU) && !defined(NO_WIDEMENU) && !defined(NO_WIDELABEL)
/* 15 Dec 2026 (z00p from the A1200: "left align the labels but keep the selection text centered";
 * NO_WIDELABEL: as before). At the full width the labels beside the gadgets start at one x in each
 * group, under the group title's text (its x + 10, then the title's leading space), instead of ending
 * against their gadgets. A label that would reach its gadget from there stays where it was. The values
 * in the gadgets stay centred. The 4:3 area and the classic menu: as before. */
static void big_label(int bx, int x, int gy, const char *t)
{
	struct RastPort *rp = mwin->RPort;
	int n = strlen(t), lx = OX + BX(bx + 10) + TextLength(rp, (STRPTR)" ", 1);
	if (!BIG_WIDE || lx + TextLength(rp, (STRPTR)t, n) > OX + BX(x - 6)) { label(x, gy, t); return; }
	SetAPen(rp, P_BLACK); SetBPen(rp, P_BG); SetDrMd(rp, JAM2);
	Move(rp, lx, OY + BYB(gy + (GH - FH) / 2 + TXB(rp)));
	Text(rp, (STRPTR)t, n);
}
#define BIG_LABEL(bx, x, gy, t) big_label(bx, x, gy, t)
#else
#define BIG_LABEL(bx, x, gy, t) label(x, gy, t)
#endif

#ifndef NO_MEDIANAME
/* 30 Nov 2026 (z00p): the Media fields show the file's name only (no drawer, no extension), cut at the
 * end with "..." when it doesn't fit; the full paths stay here and in the SysMenu (prefs, status line) */
static char media_path[4][SYS_PATH], media_name[4][SYS_PATH];
static int media_chars[4];
static int media_ix(int id) { return id == G_CART ? 0 : id == G_DISKA ? 1 : id == G_DISKB ? 2 : id == G_TAPE ? 3 : -1; }
static STRPTR media_short(int i)
{
	char *d = media_name[i], *dot;
	int n = media_chars[i];
	strncpy(d, (char *)FilePart((STRPTR)media_path[i]), SYS_PATH - 1); d[SYS_PATH - 1] = 0;
	dot = strrchr(d, '.');
#if !defined(NO_BIGMENU) && !defined(NO_WIDEMENU) && !defined(NO_WIDEEXT)
	/* 15 Dec 2026 (z00p from the A1200: "show the file extension with extra room"; NO_WIDEEXT: as
	 * before): at the full width the name keeps its extension when it fits (system.cpr); a longer one
	 * is cut before the extension ("Some Long Gam...dsk") when there is room for 4 characters of it */
	if (BIG_WIDE && dot && dot != d && strlen(dot) <= 5) {
		int e = strlen(dot), k = n - e - 2;
		char ext[6];
		if ((int)strlen(d) <= n) return (STRPTR)d;
		if (k >= 4) {
			strcpy(ext, dot);
			while (k > 1 && d[k - 1] == ' ') k--;
			strcpy(d + k, "..");
			strcat(d, ext);
			return (STRPTR)d;
		}
	}
#endif
	if (dot && dot != d && strlen(dot) <= 5) *dot = 0;   /* .cpr .dsk .cdt .tzx ... */
	if (n >= 4 && (int)strlen(d) > n) {   /* cut at the end, no space before the dots */
		int k = n - 3;
		while (k > 1 && d[k - 1] == ' ') k--;
		strcpy(d + k, "...");
	}
	return (STRPTR)d;
}
/* a read-only field (the font is fixed-width: topaz 8 or the big menu's pixel font) */
static struct Gadget *media_field(struct Gadget *g, struct NewGadget *ng, const char *value, int idstr)
{
	int i = media_ix(idstr);
	struct TextFont *f = OpenFont(ng->ng_TextAttr);
	int cw = f && f->tf_XSize ? f->tf_XSize : 8;
	if (f) CloseFont(f);
	media_chars[i] = (ng->ng_Width - 12) / cw;
	strncpy(media_path[i], value, SYS_PATH - 1); media_path[i][SYS_PATH - 1] = 0;
	return gad[idstr] = CreateGadget(TEXT_KIND, g, ng, GTTX_Text, (ULONG)media_short(i), GTTX_Border, TRUE, TAG_DONE);
}
#endif

static struct Gadget *row(struct Gadget *g, struct NewGadget *ng, int y, const char *value, int idstr, int idload, int ideject)
{
	ng->ng_LeftEdge = OX + BX(120); ng->ng_TopEdge = OY + BY(y); ng->ng_Width = BX(idstr == G_TAPE ? 290 : 360); ng->ng_Height = BY(GH);
	ng->ng_GadgetText = NULL; ng->ng_GadgetID = idstr; ng->ng_Flags = 0;
#ifndef NO_MEDIANAME
	g = media_field(g, ng, value, idstr);
#else
	g = gad[idstr] = CreateGadget(STRING_KIND, g, ng, GTST_String, (ULONG)value, GTST_MaxChars, SYS_PATH - 1, TAG_DONE);
#endif
	ng->ng_LeftEdge = OX + BX(488); ng->ng_Width = BX(64); ng->ng_GadgetText = (STRPTR)"Load..."; ng->ng_GadgetID = idload;
	g = gad[idload] = CreateGadget(BUTTON_KIND, g, ng, TAG_DONE);
	ng->ng_LeftEdge = OX + BX(558); ng->ng_Width = BX(62); ng->ng_GadgetText = (STRPTR)"Eject"; ng->ng_GadgetID = ideject;
	g = gad[ideject] = CreateGadget(BUTTON_KIND, g, ng, TAG_DONE);
	return g;
}

/* the Tape row: a shorter string gadget and a Rewind button before Load... / Eject */
static struct Gadget *tape_row(struct Gadget *g, struct NewGadget *ng, int y, const char *value)
{
	g = row(g, ng, y, value, G_TAPE, G_TAPELOAD, G_TAPEEJECT);
	if (!g) return NULL;
	ng->ng_LeftEdge = OX + BX(418); ng->ng_TopEdge = OY + BY(y); ng->ng_Width = BX(64); ng->ng_Height = BY(GH);
	ng->ng_GadgetText = (STRPTR)"Rewind"; ng->ng_GadgetID = G_TAPEREW; ng->ng_Flags = 0;
	return gad[G_TAPEREW] = CreateGadget(BUTTON_KIND, g, ng, TAG_DONE);
}

static struct Gadget *button(struct Gadget *g, struct NewGadget *ng, int x, int y, int w, int h, int id, const char *label, int disabled)
{
	ng->ng_LeftEdge = OX + BX(x); ng->ng_TopEdge = OY + BY(y); ng->ng_Width = BX(w); ng->ng_Height = BY(h);
	ng->ng_GadgetText = (STRPTR)label; ng->ng_GadgetID = id; ng->ng_Flags = 0;
	return gad[id] = CreateGadget(BUTTON_KIND, g, ng, GA_Disabled, disabled, TAG_DONE);
}

/* the Settings group's cycle gadgets: x of the gadgets, right of their labels */
#define SET_X 324
#define SET_GX (SET_X + 12 + 6 * 8 + 6)
static struct Gadget *cycle(struct Gadget *g, struct NewGadget *ng, int y, int id, STRPTR *labels, int active)
{
	ng->ng_LeftEdge = OX + BX(SET_GX); ng->ng_TopEdge = OY + BY(y); ng->ng_Width = BX(620 - SET_GX); ng->ng_Height = BY(GH);
	ng->ng_GadgetText = NULL; ng->ng_GadgetID = id; ng->ng_Flags = 0;
	return gad[id] = CreateGadget(CYCLE_KIND, g, ng, GTCY_Labels, (ULONG)labels, GTCY_Active, active, TAG_DONE);
}
#ifndef NO_BIGMENU
static struct Gadget *big_cycle(struct Gadget *g, struct NewGadget *ng, int x, int x1, int y, int id, STRPTR *labels, int active)
{
	ng->ng_LeftEdge = OX + BX(x); ng->ng_TopEdge = OY + BY(y); ng->ng_Width = BX(x1 - x); ng->ng_Height = BY(GH);
	ng->ng_GadgetText = NULL; ng->ng_GadgetID = id; ng->ng_Flags = 0;
	return gad[id] = CreateGadget(CYCLE_KIND, g, ng, GTCY_Labels, (ULONG)labels, GTCY_Active, active, TAG_DONE);
}
/* a Media row right of its label: the path, (Rewind,) Load..., Eject; rows big_lstep apart */
static struct Gadget *big_media(struct Gadget *g, struct NewGadget *ng, int i, const char *value, int idstr, int idload, int ideject, int rew)
{
	int y = y_media + FH + 1 + i * big_lstep;
	int xe = BIG_LX1 - 48, xl = xe - 4 - 64, xr = xl - 4 - 56;   /* Eject, Load..., Rewind from the right */
	ng->ng_LeftEdge = OX + BX(BIG_MGX); ng->ng_TopEdge = OY + BY(y); ng->ng_Width = BX((rew ? xr : xl) - 4 - BIG_MGX); ng->ng_Height = BY(GH);
	ng->ng_GadgetText = NULL; ng->ng_GadgetID = idstr; ng->ng_Flags = 0;
#ifndef NO_MEDIANAME
	g = media_field(g, ng, value, idstr);
#else
	g = gad[idstr] = CreateGadget(STRING_KIND, g, ng, GTST_String, (ULONG)value, GTST_MaxChars, SYS_PATH - 1, TAG_DONE);
#endif
	if (rew) g = button(g, ng, xr, y, 56, GH, G_TAPEREW, "Rewind", 0);
	g = button(g, ng, xl, y, 64, GH, idload, "Load...", 0);
	return button(g, ng, xe, y, 48, GH, ideject, "Eject", 0);
}
static struct Gadget *big_gadgets(struct Gadget *g, struct NewGadget *ng, struct SysMenu *m)
{
	int r0 = y_mach + FH + 1, l0 = y_mach + FH + 1, c0 = y_ctl + FH + 1;
	/* left: Machine (the classic menu's full words fit here), then Media */
	g = big_cycle(g, ng, BIG_MGX, BIG_LX1, l0, G_MODEL, model_labels, model_of(m));
	g = big_cycle(g, ng, BIG_MGX, BIG_LX1, l0 + big_lstep, G_SPEED, speed_labels, m->speed ? 1 : 0);
	g = big_media(g, ng, 0, m->cart, G_CART, G_CARTLOAD, G_CARTEJECT, 0);
	g = big_media(g, ng, 1, m->diska, G_DISKA, G_DISKALOAD, G_DISKAEJECT, 0);
	g = big_media(g, ng, 2, m->diskb, G_DISKB, G_DISKBLOAD, G_DISKBEJECT, 0);
	g = big_media(g, ng, 3, m->tape, G_TAPE, G_TAPELOAD, G_TAPEEJECT, 1);
	/* right: Screen Options, then Control */
#ifndef NO_RTGMODE
	g = big_cycle(g, ng, BIG_RGX, 620, r0, G_RTGMODE, big_mode_labels, 0);
	r0 += big_rstep;   /* the rows below one lower */
#endif
	g = big_cycle(g, ng, BIG_RGX, 620, r0, G_SCAN, big_scan_labels, m->scan > 0 && m->scan < SYS_SCANS ? m->scan : 0);
	g = big_cycle(g, ng, BIG_RGX, 620, r0 + big_rstep, G_SKIP, big_skip_labels, skip_index(m->skip));
	g = big_cycle(g, ng, BIG_RGX, 620, r0 + 2 * big_rstep, G_REFRESH, big_refresh_labels, refresh_index(m->refresh));
	g = big_cycle(g, ng, BIG_RGX, 620, c0, G_PAD, big_pad_labels, PAD_IX(m));
#ifndef NO_PAD2
	g = big_cycle(g, ng, BIG_RGX, 620, c0 + big_rstep, G_PAD2, big_pad2_labels, PAD2_IX(m));
	c0 += big_rstep;
#endif
	g = big_cycle(g, ng, BIG_RGX, 620, c0 + big_rstep, G_JOY, big_joy_labels, m->joykeys >= 0 && m->joykeys <= 3 ? m->joykeys : 0);
	g = button(g, ng, 12, y_buttons, 148, GH + 1, G_POWER, "Power ON", 0);
	g = button(g, ng, 168, y_buttons, 148, GH + 1, G_RESET, "Reset", 0);
	g = button(g, ng, 324, y_buttons, 148, GH + 1, G_CONTINUE, "Continue", !m->can_continue);
	return button(g, ng, 480, y_buttons, 148, GH + 1, G_QUIT, "Exit", 0);
}
#endif

/* A menu screen with everything on it. The next menu is opened BEFORE the old one is closed
 * (RTG, 26 Oct 2026): nothing else (Workbench, an AGA screen) shows in between, whether the
 * next menu is a Save Prefs, an option that reopens it, or the one after Help. */
struct MenuHold { struct Screen *scr; struct Window *win; struct Menu *strip; struct Gadget *gl; APTR vi; int rtg; };
static int menu_rtg;                 /* the open menu screen is an RTG screen */
int Sys_MenuOnRtg(void) { return mscr && menu_rtg; }
void (*Sys_MenuOpenedHook)(void);

static void menu_detach(struct MenuHold *h)
{
	h->scr = mscr; h->win = mwin; h->strip = menustrip; h->gl = glist; h->vi = vi; h->rtg = menu_rtg;
	mscr = NULL; mwin = NULL; menustrip = NULL; glist = NULL; vi = NULL; menu_rtg = 0;
}

static void menu_free(struct MenuHold *h)
{
#ifndef NO_BIGMENU
	if (h->win) { ClearMenuStrip(h->win); CloseWindow(h->win); Big_TitleFree(h->win); h->win = NULL; }
#else
	if (h->win) { ClearMenuStrip(h->win); CloseWindow(h->win); h->win = NULL; }
#endif
	if (h->strip) { FreeMenus(h->strip); h->strip = NULL; }
	if (h->gl) { FreeGadgets(h->gl); h->gl = NULL; }
	if (h->vi) { FreeVisualInfo(h->vi); h->vi = NULL; }
	if (h->scr) { CloseScreen(h->scr); h->scr = NULL; Sys_Log("menu: closed (%s screen)", h->rtg ? "RTG" : "AGA"); }
}

static void close_menu(void)
{
	struct MenuHold h;
	menu_detach(&h);
	menu_free(&h);
}

#ifndef NO_BIGMENU
static void big_frame(void)
{
	static const char *const ml[4] = { "Cartridge:", "Drive A:", "Drive B:", "Tape:" };
#ifndef NO_RTGMODE
	static const char *const sl[BIG_SROWS] = { "Mode:", "Scanlines:", "Skip:", "Refresh:" };
#else
	static const char *const sl[BIG_SROWS] = { "Scanlines:", "Skip:", "Refresh:" };
#endif
#if !defined(NO_PAD2) && !defined(NO_PORTNAMES)
	static const char *const cl2[BIG_CROWS] = { "Joy port:", "Mouse port:", "Joy keys:" };   /* 2.3: Amiga port 2 / port 1 */
#elif !defined(NO_PAD2)
	static const char *const cl2[BIG_CROWS] = { "Pad 1:", "Pad 2:", "Joy keys:" };
#else
	static const char *const cl2[BIG_CROWS] = { "Pad 1:", "Joy keys:" };
#endif
	static const char *const cl[4] = { "Arnold for Amiga (GPL-2)", "CPC / CPC Plus emulator", "core: Kevin Thacker", "Amiga version: z00p" };
	static const int cp[4] = { P_DBLUE, P_BLACK, P_BLACK, P_RED };
	struct RastPort *rp = mwin->RPort;
	int i;
	sides();
	logo(14, y_head + 2);
	/* the credits panel beside the logo, recessed like it, the lines centred */
	DrawBevelBox(rp, OX + BX(324), OY + BY(y_head), BX(304), BY(52), GT_VisualInfo, (ULONG)vi, GTBB_Recessed, TRUE, TAG_DONE);
	SetBPen(rp, P_BG); SetDrMd(rp, JAM2);
	for (i = 0; i < 4; i++) {
		SetAPen(rp, cp[i]);
		Move(rp, OX + BX(476) - TextLength(rp, (STRPTR)cl[i], strlen(cl[i])) / 2, OY + BYB(y_head + 4 + i * 12 + TXB(rp)));
		Text(rp, (STRPTR)cl[i], strlen(cl[i]));
	}
	/* left: Machine, then Media down to the line the right column ends on */
	box(12, y_mach, BIG_LW, 2 * big_lstep + FH + 3, " Machine ");
	BIG_LABEL(12, BIG_MGX, y_mach + FH + 1, "Model:");
	BIG_LABEL(12, BIG_MGX, y_mach + FH + 1 + big_lstep, "Speed:");
	box(12, y_media, BIG_LW, y_end - y_media, " Media ");
	for (i = 0; i < 4; i++) BIG_LABEL(12, BIG_MGX, y_media + FH + 1 + i * big_lstep, ml[i]);
	/* right: Screen Options, then Control */
	box(BIG_RX, y_mach, 628 - BIG_RX, BIG_SROWS * big_rstep + FH + 3, " Screen Options ");
	for (i = 0; i < BIG_SROWS; i++) BIG_LABEL(BIG_RX, BIG_RGX, y_mach + FH + 1 + i * big_rstep, sl[i]);
	box(BIG_RX, y_ctl, 628 - BIG_RX, y_end - y_ctl, " Control ");
	for (i = 0; i < BIG_CROWS; i++) BIG_LABEL(BIG_RX, BIG_RGX, y_ctl + FH + 1 + i * big_rstep, cl2[i]);
	DrawBevelBox(rp, OX + BX(12), OY + BY(y_status), BX(616), BY(FH + 4), GT_VisualInfo, (ULONG)vi, GTBB_Recessed, TRUE, TAG_DONE);
}
#endif

static void draw_frame(struct SysMenu *m)
{
	int r0 = y_head + FH + 1;
#ifndef NO_BIGMENU
	if (Big_On) { big_frame(); return; }
#endif
	logo(14, y_head + 2);
	box(SET_X, y_head, 628 - SET_X, 3 * ROW + FH + 3, " Settings ");
	label(SET_GX, r0, "Model:");
	label(SET_GX, r0 + ROW, "Video:");
	label(SET_GX, r0 + 2 * ROW, "Speed:");

	box(12, y_media, 616, 4 * ROW + FH + 3, " Media ");
	label(120, y_media + FH + 1, "Cartridge:");
	label(120, y_media + FH + 1 + ROW, "Drive A:");
	label(120, y_media + FH + 1 + 2 * ROW, "Drive B:");
	label(120, y_media + FH + 1 + 3 * ROW, "Tape:");
	draw_settings(m);

	/* the status line sits in a recessed field */
	DrawBevelBox(mwin->RPort, OX + BX(12), OY + BY(y_status), BX(616), BY(FH + 4), GT_VisualInfo, (ULONG)vi, GTBB_Recessed, TRUE, TAG_DONE);
}

#ifdef SOUNDMENU
/* the AHI Mode submenu's first line: "AHI: <mode name>", or "AHI default" in Automatic. The name is
 * looked up when the mode changes (ahi.device opened for it; not below a 68040, where AHI is greyed). */
static char ahi_info_text[64] = "AHI default";
static unsigned long ahi_info_id;
static int ahi_info_done;
static void ahi_info(struct SysMenu *m)
{
	char name[48];
	int r;
	if (ahi_info_done && ahi_info_id == m->ahimode) return;
	ahi_info_done = 1; ahi_info_id = m->ahimode;
	if (!m->ahimode) { strcpy(ahi_info_text, "AHI default"); return; }
	r = Sys_AhiAllowed() ? Sys_AhiModeName(m->ahimode, name, sizeof name) : -1;
	if (r > 0) sprintf(ahi_info_text, "AHI: %.48s", name);
	else sprintf(ahi_info_text, r ? "AHI: $%08lX" : "AHI: $%08lX (not found)", m->ahimode);
}
#endif

/* the checkmarks in the menus from the settings */
static void set_checks(struct SysMenu *m)
{
	int i;
	int on[] = { M_SKIP0 + skip_index(m->skip), M_REF1 + refresh_index(m->refresh),
	             M_JOY0 + (m->joykeys >= 0 && m->joykeys <= 3 ? m->joykeys : 0), M_PAD0 + PAD_IX(m),
	             M_SPEED50 + (m->speed ? 1 : 0), M_VIDAUTO + video_of(m), M_MODEL464 + model_of(m),
	             M_SCAN0 + (m->scan > 0 && m->scan < SYS_SCANS ? m->scan : 0),
	             M_TONE0 + (m->tone > 0 && m->tone <= 2 ? m->tone : 0)
#ifndef NO_PAD2
	             , M_P2_0 + PAD2_IX(m)
#endif
	             };
	for (i = 0; nmx[i].nm_Type != NM_END; i++) {
		int id = (int)(ULONG)nmx[i].nm_UserData, k, want = 0;
		if (!(nmx[i].nm_Flags & CHECKIT)) continue;
		for (k = 0; k < (int)(sizeof on / sizeof on[0]); k++) if (on[k] == id) want = 1;
		if (id >= M_PRESET0 && id < M_PRESET0 + MAXPRESETS) want = KeyMap_PresetOf(m->remap) == id - M_PRESET0;
		if (id == M_SOUND) want = m->sound ? 1 : 0;
		if (id == M_HIRES) want = m->hires ? 1 : 0;
		if (id == M_TALL) want = m->tall ? 1 : 0;
		if (id == M_WIDE) want = m->wide ? 1 : 0;
		if (id == M_RTG) want = m->rtg ? 1 : 0;
		if (id == M_DISKWRITE) want = m->diskwrite ? 1 : 0;
		if (id == M_FASTTAPE) want = m->fasttape ? 1 : 0;
		if (id == M_TAPESOUND) want = m->tapesound ? 1 : 0;
		if (id == M_AUTOTAPE) want = m->autotape ? 1 : 0;
#ifndef NO_AUTODISK
		if (id == M_AUTODISK) want = m->autodisk ? 1 : 0;
#endif
		if (id == M_HDMISOUND) want = m->hdmisound ? 1 : 0;
#ifdef SOUNDMENU
		if (id == M_OUTPAULA) want = !(m->ahiout && Sys_AhiAllowed());   /* below a 68040 Paula plays, whatever is saved */
		if (id == M_OUTAHI) want = m->ahiout && Sys_AhiAllowed();
#endif
#ifndef NO_USBPADS
		if (id == M_USBPADS) want = m->usbpads ? 1 : 0;
#endif
		if (want) nmx[i].nm_Flags |= CHECKED; else nmx[i].nm_Flags &= ~CHECKED;
	}
}

static int make_menus(struct SysMenu *m)
{
	int i;
	build_menu_table();
	set_checks(m);
	/* the save state slots as the host describes them (empty, or the game) */
	for (i = 0; nmx[i].nm_Type != NM_END; i++) {
		int id = (int)(ULONG)nmx[i].nm_UserData;
		if (id >= M_SSAVE1 && id <= M_SLOAD4 && m->state_label[(id - M_SSAVE1) & 3][0])
			nmx[i].nm_Label = (STRPTR)m->state_label[(id - M_SSAVE1) & 3];
	}
#ifndef NO_RTGMODE
	for (i = 0; nmx[i].nm_Type != NM_END; i++)
		if ((int)(ULONG)nmx[i].nm_UserData == M_RTGMODESUB && nmx[i].nm_Type == NM_ITEM) {
			static char ml[40];
			sprintf(ml, "RTG mode: %s", Sys_RtgModeText);
			nmx[i].nm_Label = (STRPTR)ml;
			if (!m->rtg) nmx[i].nm_Flags |= NM_ITEMDISABLED;
		}
#endif
#ifdef SOUNDMENU
	ahi_info(m);
	for (i = 0; nmx[i].nm_Type != NM_END; i++) {
		int id = (int)(ULONG)nmx[i].nm_UserData;
		if (id == M_OUTAHI && !Sys_AhiAllowed()) nmx[i].nm_Flags |= NM_ITEMDISABLED;
		if (id == M_AHIMODESUB && !(m->ahiout && Sys_AhiAllowed())) nmx[i].nm_Flags |= NM_ITEMDISABLED;
		if (id == M_AHIINFO) { nmx[i].nm_Label = (STRPTR)ahi_info_text; nmx[i].nm_Flags |= NM_ITEMDISABLED; }
	}
#endif
	menustrip = CreateMenus(nmx, GTMN_FullMenu, TRUE, TAG_DONE);
	/* the big menu: its own tick and Amiga-key images, BARDETAILPEN on BARBLOCKPEN */
	return menustrip && LayoutMenus(menustrip, vi, BIG_MENUTAGS(menupens[BARDETAILPEN], menupens[BARBLOCKPEN]) GTMN_NewLookMenus, TRUE, TAG_DONE);
}

/* a cycle gadget changed a setting: the pull-downs' checkmarks follow */
static void refresh_menus(struct SysMenu *m)
{
	ClearMenuStrip(mwin);
	FreeMenus(menustrip); menustrip = NULL;
	if (make_menus(m)) SetMenuStrip(mwin, menustrip);
}

static void set_model(struct SysMenu *m, int model)
{
	char t[96];
	m->model = model;
	if (m->can_continue && m->running_model >= 0 && model != m->running_model)
		sprintf(t, "%s: takes effect on Power ON (running: %s).", (char *)model_labels[model], (char *)model_labels[m->running_model]);
	else if (model < SYS_MODEL_PLUS)
		sprintf(t, "%s: system ROMs, no cartridge. Power ON starts it.", (char *)model_labels[model]);
	else
		sprintf(t, "%s: takes effect on Power ON.", (char *)model_labels[model]);
	status(t);
}

#ifndef NO_BIGMENU
static int big_dead;                 /* the big screen failed: the classic RTG menu from then on */
static struct TextAttr *bigattr;     /* the big menu's font */
#endif
static int open_menu(struct SysMenu *m)
{
	struct NewGadget ng;
	struct Gadget *g;
	struct DimensionInfo dims;
	ULONG modeid = Sys_ModeID(HIRES_KEY);
	int sh = 256, wh, wl = 0, wt;

	layout();
#ifndef NO_BIGMENU
	memset(gad, 0, sizeof gad);   /* the big and classic menus have different gadgets: none left from the last one */
#endif
	/* pens 8-15: the logo picture's colours */
	{
		int i;
		for (i = 0; i < 8; i++) {
			menupal[1 + (8 + i) * 3] = Arnold_LogoPalette[i][0] * 0x01010101UL;
			menupal[2 + (8 + i) * 3] = Arnold_LogoPalette[i][1] * 0x01010101UL;
			menupal[3 + (8 + i) * 3] = Arnold_LogoPalette[i][2] * 0x01010101UL;
		}
	}
	/* the mode's own height: 256 lines PAL, 200 NTSC */
	if (GetDisplayInfoData(NULL, (UBYTE *)&dims, sizeof dims, DTAG_DIMS, modeid) > 0)
		sh = dims.Nominal.MaxY - dims.Nominal.MinY + 1;
	if (sh < 200) sh = 200;
	if (sh > 256) sh = 256;
	/* RTG screen on (26 Oct 2026): the menu on an 8-bit RTG screen too (the smallest mode of
	 * 640x256 or more), so the picture stays on the RTG output (HDMI) between play and menu;
	 * the 640-wide window is centred on it. No RTG mode, or refused: the AGA menu screen. */
	mscr = NULL; menu_rtg = 0;
#ifndef NO_BIGMENU
	/* The big menu (27 Nov 2026): a true-colour screen of the HDMI output's own size, 1920x1080
	 * else 1280x720, the layout at whole-number scales (amiga_bigmenu.c). Anything that fails:
	 * the classic RTG menu below, as 2.1.1. */
	Big_On = 0; Big_SX = Big_SY = Big_DX = 1;
	if (m->rtg && !Sys_RtgDead && Sys_BigMenu && !big_dead) {
		int k;
		for (k = 0; k < 2 && !mscr; k++) {
			int bw, bh, bd;
			ULONG bid = Big_FindMode(Sys_BigMenu, k, &bw, &bh, &bd);
			struct TextAttr *ta;
			if (!bid) continue;
			ta = Big_Font();
			if (ta)
				mscr = OpenScreenTags(NULL, SA_Width, bw, SA_Height, bh, SA_Depth, bd,
					SA_DisplayID, bid, SA_Font, (ULONG)ta,
					SA_Title, (ULONG)"Arnold - Amstrad CPC / CPC Plus emulator.  (c) Kevin Thacker, GPL-2.0", SA_Pens, (ULONG)menupens,
					SA_ShowTitle, TRUE, SA_Colors32, (ULONG)menupal, TAG_DONE);
			if (mscr) {
				sh = bh; wl = (bw - BX(640)) / 2; menu_rtg = 1; Big_On = 1; bigattr = ta;
				big_layout();
				Sys_Log("menu: big RTG screen mode %08lx, %dx%d, depth %d, scale %dx%d", (unsigned long)bid, bw, bh, bd, Big_SX, Big_SY);
			} else {
				Sys_Log("menu: big: %dx%d not opened%s", bw, bh, ta ? "" : " (no font)");
				Big_SX = Big_SY = Big_DX = 1;
			}
		}
		if (!mscr) big_dead = 1;
	}
	if (!mscr && m->rtg && !Sys_RtgDead) {
#else
	if (m->rtg && !Sys_RtgDead) {
#endif
		int rw, rh;
		ULONG rid = Sys_RtgMenuMode(&rw, &rh);
		if (!rid) { Sys_RtgDead = 1; if (!m->status[0]) strcpy(m->status, "RTG screen: no RTG board or 8-bit mode, AGA used."); }
		if (rid) {
			mscr = OpenScreenTags(NULL, SA_Width, rw, SA_Height, rh, SA_Depth, 8,
				SA_DisplayID, rid, SA_Font, (ULONG)&topaz8,
				SA_Title, (ULONG)"Arnold - Amstrad CPC / CPC Plus emulator.  (c) Kevin Thacker, GPL-2.0", SA_Pens, (ULONG)menupens,
				SA_ShowTitle, TRUE, SA_Colors32, (ULONG)menupal, TAG_DONE);
			if (mscr) { sh = rh; wl = (rw - 640) / 2; menu_rtg = 1; Sys_Log("menu: RTG screen mode %08lx, %dx%d", (unsigned long)rid, rw, rh); }
			else {
				Sys_Log("menu: RTG screen mode %08lx refused, AGA menu screen", (unsigned long)rid);
				Sys_RtgDead = 1; if (!m->status[0]) strcpy(m->status, "RTG screen: refused, AGA used.");
			}
		}
	}
	if (!mscr) {
	mscr = OpenScreenTags(NULL, SA_Width, 640, SA_Height, sh, SA_Depth, 4,
		SA_DisplayID, modeid, SA_Font, (ULONG)&topaz8,
		SA_Title, (ULONG)"Arnold - Amstrad CPC / CPC Plus emulator.  (c) Kevin Thacker, GPL-2.0", SA_Pens, (ULONG)menupens,
		SA_ShowTitle, TRUE, SA_Colors32, (ULONG)menupal,
		/* a screen taller than the display (overscan settings) can still be slid */
		SA_AutoScroll, TRUE, TAG_DONE);
	if (!mscr) return 0;
	Sys_Log("menu: screen mode %08lx, %d lines", (unsigned long)modeid, sh);
	}
	vi = GetVisualInfo(mscr, TAG_DONE);
	if (!vi) { close_menu(); return 0; }
	OX = mscr->WBorLeft;
	OY = mscr->WBorTop + mscr->Font->ta_YSize + 1;
	wh = OY + BY(inner_h) + mscr->WBorBottom;
	if (wh > sh - mscr->BarHeight - 1) wh = sh - mscr->BarHeight - 1;
	wt = mscr->BarHeight + 1;
#ifndef NO_BIGMENU
	if (sh > 256 && !Big_On && sh - wt - wh > 1) wt += (sh - wt - wh) / 2;   /* RTG screen (taller than any AGA one): centred; the big one at the top */
	g = CreateContext(&glist);
	memset(&ng, 0, sizeof ng);
	ng.ng_TextAttr = Big_On ? bigattr : &topaz8; ng.ng_VisualInfo = vi;
#else
	if (sh > 256 && sh - wt - wh > 1) wt += (sh - wt - wh) / 2;   /* RTG screen (taller than any AGA one): centred */
	g = CreateContext(&glist);
	memset(&ng, 0, sizeof ng);
	ng.ng_TextAttr = &topaz8; ng.ng_VisualInfo = vi;
#endif
#ifndef NO_BIGMENU
	if (Big_On) g = big_gadgets(g, &ng, m);
	else {
#endif
	g = cycle(g, &ng, y_head + FH + 1, G_MODEL, model_labels, model_of(m));
	g = cycle(g, &ng, y_head + FH + 1 + ROW, G_VIDEO, video_labels, video_of(m));
	g = cycle(g, &ng, y_head + FH + 1 + 2 * ROW, G_SPEED, speed_labels, m->speed ? 1 : 0);
	g = row(g, &ng, y_media + FH + 1, m->cart, G_CART, G_CARTLOAD, G_CARTEJECT);
	g = row(g, &ng, y_media + FH + 1 + ROW, m->diska, G_DISKA, G_DISKALOAD, G_DISKAEJECT);
	g = row(g, &ng, y_media + FH + 1 + 2 * ROW, m->diskb, G_DISKB, G_DISKBLOAD, G_DISKBEJECT);
	g = tape_row(g, &ng, y_media + FH + 1 + 3 * ROW, m->tape);
	g = button(g, &ng, 12, y_buttons, 148, GH + 1, G_POWER, "Power ON", 0);
	g = button(g, &ng, 168, y_buttons, 148, GH + 1, G_RESET, "Reset", 0);
	g = button(g, &ng, 324, y_buttons, 148, GH + 1, G_CONTINUE, "Continue", !m->can_continue);
	g = button(g, &ng, 480, y_buttons, 148, GH + 1, G_QUIT, "Exit", 0);
#ifndef NO_BIGMENU
	}
#endif
	if (!g) { close_menu(); return 0; }
	if (!make_menus(m)) { close_menu(); return 0; }
	/* version, credit and build time (date and hh:mm) in the title bar */
	sprintf(wintitle, "Arnold v2.6.1 for Amiga - core: Kevin Thacker - built %.6s %.4s %.5s", __DATE__, __DATE__ + 7, __TIME__);
#ifndef NO_BIGMENU
	if (Big_On) {   /* room at the left of the title bar for the big close gadget */
		int n = Big_TitleWidth(OY) / (mscr->RastPort.Font ? mscr->RastPort.Font->tf_XSize : 8) + 1, l = strlen(wintitle);
		if (l + n < (int)sizeof wintitle) { memmove(wintitle + n, wintitle, l + 1); memset(wintitle, ' ', n); }
	}
#endif
	mwin = OpenWindowTags(NULL, WA_CustomScreen, (ULONG)mscr, WA_Left, wl, WA_Top, wt,
		WA_Width, BX(640), WA_Height, wh,
		WA_Title, (ULONG)wintitle,
		WA_DepthGadget, BIG_SYSGAD(TRUE), WA_CloseGadget, BIG_SYSGAD(TRUE), WA_DragBar, FALSE,
		WA_Activate, TRUE, WA_NewLookMenus, TRUE, BIG_WINTAGS(menupens[BARDETAILPEN], menupens[BARBLOCKPEN])
		WA_Gadgets, (ULONG)glist, WA_SimpleRefresh, TRUE,
		WA_IDCMP, IDCMP_GADGETUP | IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_RAWKEY | IDCMP_MENUPICK | IDCMP_EXTENDEDMOUSE | BUTTONIDCMP | STRINGIDCMP | CYCLEIDCMP,
		TAG_DONE);
	if (!mwin) { close_menu(); return 0; }
	SetMenuStrip(mwin, menustrip);
#ifndef NO_BIGMENU
	Big_TitleGadgets(mwin, 1, 1);
#endif
	draw_frame(m);
	GT_RefreshWindow(mwin, NULL);
	{
		char line[SYS_PATH + 32];
		snprintf(line, sizeof line, "%s  %sPrefs: %s%s", m->status[0] ? m->status : (m->can_continue ? "Paused: Help returns here, Continue resumes." : "Ready."),
			m->tapepos, m->prefs[0] ? (char *)FilePart((STRPTR)m->prefs) : "(none)", m->game_prefs == 2 ? " +db" : m->game_prefs ? " +game" : "");
		m->status[0] = 0;
		status(line);
	}
	return 1;
}

static void take_strings(struct SysMenu *m)
{
#ifndef NO_MEDIANAME
	strcpy(m->cart, media_path[0]); strcpy(m->diska, media_path[1]);
	strcpy(m->diskb, media_path[2]); strcpy(m->tape, media_path[3]);
#else
	strncpy(m->cart, (char *)((struct StringInfo *)gad[G_CART]->SpecialInfo)->Buffer, SYS_PATH - 1);
	strncpy(m->diska, (char *)((struct StringInfo *)gad[G_DISKA]->SpecialInfo)->Buffer, SYS_PATH - 1);
	strncpy(m->diskb, (char *)((struct StringInfo *)gad[G_DISKB]->SpecialInfo)->Buffer, SYS_PATH - 1);
	strncpy(m->tape, (char *)((struct StringInfo *)gad[G_TAPE]->SpecialInfo)->Buffer, SYS_PATH - 1);
#endif
}

#ifndef NO_MEDIANAME
static void set_string(int id, const char *v)
{
	int i = media_ix(id);
	strncpy(media_path[i], v, SYS_PATH - 1); media_path[i][SYS_PATH - 1] = 0;
	GT_SetGadgetAttrs(gad[id], mwin, NULL, GTTX_Text, (ULONG)media_short(i), TAG_DONE);
}
#else
static void set_string(int id, const char *v) { GT_SetGadgetAttrs(gad[id], mwin, NULL, GTST_String, (ULONG)v, TAG_DONE); }
#endif
#ifndef NO_BIGMENU
static void set_cycle(int id, int v) { if (gad[id]) GT_SetGadgetAttrs(gad[id], mwin, NULL, GTCY_Active, v, TAG_DONE); }   /* the big menu has no Video gadget */
#else
static void set_cycle(int id, int v) { GT_SetGadgetAttrs(gad[id], mwin, NULL, GTCY_Active, v, TAG_DONE); }
#endif

static void redraw_after_picture(struct SysMenu *m)
{
	/* the picture changed the pens and the window contents: put both back */
	LoadRGB32(&mscr->ViewPort, (ULONG *)menupal);
	SetAPen(mwin->RPort, P_BG);
	RectFill(mwin->RPort, OX, OY, mwin->Width - mwin->BorderRight - 1, mwin->Height - mwin->BorderBottom - 1);
	RefreshWindowFrame(mwin);
	draw_frame(m);
	RefreshGList(glist, mwin, NULL, -1);
	GT_RefreshWindow(mwin, NULL);
}

/* Rewind (button or Project menu): done by the host on Continue / Reset;
 * Power ON always starts the tape from the beginning */
static void rewind_tape(struct SysMenu *m)
{
	take_strings(m);
	if (!m->tape[0]) { status("Rewind: no tape in the deck."); return; }
	m->tape_rewind = 1;
	status("Tape: rewound to the start (on Continue or Reset).");
}

/* one chosen menu item; returns a SYS_MENU_ result to leave with,
 * MENU_REOPEN, or -1 */
static int menus_dirty;
static void edit_keymap(struct SysMenu *m)
{
	if (Sys_KeyMapEdit(mscr, mwin, vi, m->remap)) {
		status(m->remap[0] ? "Key map applied. Save for game keeps it." : "Key map cleared.");
		menus_dirty = 1;   /* the preset checkmarks follow */
	}
	ActivateWindow(mwin);   /* the editor was the active window: give the keyboard back */
	draw_settings(m);
}
/* RTG screen ticked or unticked: the menu (and, from Continue or Power ON, the picture) switches at once */
static void rtg_set(struct SysMenu *m, int on)
{
	m->rtg = on;
	if (on) Sys_RtgDead = 0;   /* ticked again: try once more */
	strcpy(m->status, !on ? "RTG screen off: the AGA screen from here on."
		: Sys_RtgAvailable() ? "RTG screen on: the menu and the picture stay on it."
		: "RTG screen: no RTG board or 8-bit mode found, AGA stays.");
}

/* RTG scanlines chosen (Display menu, or N in the menu for the next one): used from the next Continue / Power ON */
static void scan_set(struct SysMenu *m, int k)
{
	static const char *const what[SYS_SCANS] = { "off (the sharp 1x picture)", "hard 25%", "hard 50%", "hard 75%",
		"blended light", "blended", "blended strong" };
	char t[96];
	m->scan = k >= 0 && k < SYS_SCANS ? k : 0;
	sprintf(t, "RTG scanlines: %s.%s", what[m->scan], m->rtg ? " Continue shows it." : " Tick RTG screen to see them.");
	status(t);
}

/* a sound tone chosen (Options menu, hdmifilt): used from the next Continue */
static void tone_status(int k)
{
	static const char *const what[3] = { "bright, the sound as made", "soft (6 dB/oct at 4.5 kHz)",
		"warm (12 dB/oct at 3.3 kHz, as the A1200's filter)" };
	char t[96];
	sprintf(t, "Sound tone: %s.", what[k >= 0 && k <= 2 ? k : 0]);
	status(t);
}

#ifndef NO_RTGMODE
/* the RTG play mode (issue #2): Pick mode... (ASL requester, only the modes Arnold can use) or Automatic;
 * used from the next Continue / Power ON, kept by Save Prefs. The big menu's Mode gadget goes back to
 * the mode with its new name; the pull-down's label follows (menus_dirty, or the caller's refresh). */
static void rtgmode_shown(void)
{
#ifndef NO_BIGMENU
	if (Big_On && gad[G_RTGMODE]) GT_SetGadgetAttrs(gad[G_RTGMODE], mwin, NULL, GTCY_Labels, (ULONG)big_mode_labels, GTCY_Active, 0, TAG_DONE);
#endif
	menus_dirty = 1;
}
static void rtgmode_pick(void)
{
	char t[96];
	int r = Sys_RtgModePick(mwin, mscr);
#ifndef NO_BIGMENU
	sides();   /* the requester may have covered them */
#endif
	if (r < 0) status("RTG mode: no RTG board found.");
	else if (r) { sprintf(t, "RTG mode: %s from the next Continue / Power ON.", Sys_RtgModeText); status(t); }
	else status("RTG mode: unchanged.");
	rtgmode_shown();
}
static void rtgmode_auto(void)
{
	Sys_RtgModeAuto();
	status("RTG mode: Automatic from the next Continue / Power ON.");
	rtgmode_shown();
}
#endif

#ifndef NO_PAD2
/* Pad 2 chosen (Control's Pad 2 gadget or Controls > Pad 2): Amiga port 1 as CPC joystick 2, from the
 * next Continue / Power ON; kept by Save Prefs */
static void pad2_set(struct SysMenu *m, int k)
{
#ifndef NO_PORTNAMES
	static const char *const pt[SYS_PAD2_TYPES] = { "Mouse port: none. It is left to the mouse.",
		"Mouse port (CPC joystick 2): joystick or 2-button pad.", "Mouse port (CPC joystick 2): CD32 pad.",
		"Mouse port (CPC joystick 2): KTRL CD32+ (try if buttons flicker)." };
#else
	static const char *const pt[SYS_PAD2_TYPES] = { "Pad 2: none. Port 1 is left to the mouse.",
		"Pad 2 (port 1, CPC joystick 2): joystick or 2-button pad.", "Pad 2 (port 1, CPC joystick 2): CD32 pad.",
		"Pad 2 (port 1): KTRL CD32+ (try it if CD32 pad buttons flicker)." };
#endif
	m->pad2 = k >= 0 && k < SYS_PAD2_TYPES ? k : SYS_PAD2_NONE;
	status(pt[m->pad2]);
}
#endif

#ifdef SOUNDMENU
/* Sound Output and AHI Mode (13 Dec 2026): used from the next Continue / Power ON, kept by Save Prefs;
 * a choice here replaces the AHIMODE word until Arnold quits. AHI Mode is greyed with Paula: the
 * pull-downs are built again (menus_dirty). */
/* AHI on the AGA screen (z00p, 13 Dec 2026 ~22:00): with an Emu68 HDMI mode the sound comes out of the
 * PiStorm's HDMI, heard only if the AGA picture goes out there too. Once per switch to AHI or mode pick,
 * never at start-up nor on the RTG screen; 1 = warned (the status line says it). */
static int ahi_aga_warn(struct SysMenu *m)
{
	struct EasyStruct es = { sizeof(struct EasyStruct), 0, (STRPTR)"AHI on the AGA screen",
		(STRPTR)"AHI's sound comes out of the PiStorm's HDMI.\nOn the AGA screen you only hear it if the AGA\n"
		"picture also goes out through that HDMI\n(e.g. a Flamethrower). Not tested yet.", (STRPTR)"OK" };
	if (!m->ahiout || (m->rtg && !Sys_RtgDead) || !Sys_AhiIsHdmi(m->ahimode)) return 0;
	/* the menu window is simple refresh: what Pick AHI Mode's requester covered is repaired in the
	 * event loop, which this requester would hold up (a blank patch until OK, z00p 14 Dec 2026):
	 * repair it first, as the loop's IDCMP_REFRESHWINDOW does (nothing to do if nothing was covered) */
	GT_BeginRefresh(mwin); draw_frame(m); GT_EndRefresh(mwin, TRUE);
	EasyRequest(mwin, &es, NULL);
#ifndef NO_BIGMENU
	sides();   /* the requester may have covered them */
#endif
	status(SYS_AHI_AGA_TEXT);
	return 1;
}
static void sound_output(struct SysMenu *m, int ahi)
{
	int was = m->ahiout;
	if (m->ahiout != ahi) menus_dirty = 1;
	m->ahiout = ahi; m->ahifail = 0;
	if (ahi && !was && ahi_aga_warn(m)) return;
	status(ahi ? "Sound Output: AHI, from the next Continue / Power ON." : "Sound Output: Paula, from the next Continue / Power ON.");
}
static void ahimode_pick(struct SysMenu *m)
{
	char t[96];
	unsigned long id = m->ahimode;
	int r = Sys_AhiModePick(mwin, mscr, &id);
#ifndef NO_BIGMENU
	sides();   /* the requester may have covered them */
#endif
	if (r < 0) { status("AHI Mode: no ahi.device (version 4 or later) found."); return; }
	if (!r) { status("AHI Mode: unchanged."); return; }
	m->ahimode = id; m->ahiout = 1; m->ahifail = 0;   /* picking a mode also sets Sound Output to AHI */
	menus_dirty = 1;
	ahi_info(m);
	if (ahi_aga_warn(m)) return;
	sprintf(t, strlen(ahi_info_text) <= 38 ? "%s, from the next Continue / Power ON." : "%s, from the next start.", ahi_info_text);
	status(t);
}
static void ahimode_auto(struct SysMenu *m)
{
	m->ahimode = 0; m->ahifail = 0;
	menus_dirty = 1;
	if (ahi_aga_warn(m)) return;
	status("AHI Mode: Automatic (AHI Prefs' mode), from the next Continue / Power ON.");
}
#endif

static int menu_pick(struct SysMenu *m, struct MenuItem *item)
{
	int id = (int)(ULONG)GTMENUITEM_USERDATA(item);
	int checked = (item->Flags & CHECKED) != 0;
	if (id >= M_PRESET0 && id < M_PRESET0 + MAXPRESETS) {
		char t[96];
		const struct KeyPreset *kp = &KeyMap_Presets[id - M_PRESET0];
		strcpy(m->remap, kp->remap);
		sprintf(t, "Key map: %s.%s", kp->label, kp->remap[0] ? " Save for game keeps it." : "");
		status(t);
		draw_settings(m);
		return -1;
	}
	switch (id) {
	case M_KEYEDIT: edit_keymap(m); break;
#ifndef NO_RTGMODE
	case M_RTGPICK: rtgmode_pick(); break;
	case M_RTGAUTO: rtgmode_auto(); break;
#endif
	case M_LOADCART: take_strings(m); if (ASK_FILE("Insert cartridge (.cpr)", m->cart, 0)) set_string(G_CART, m->cart); break;
	case M_LOADA: take_strings(m); if (ASK_FILE(TITLE_DISKA, m->diska, 1)) set_string(G_DISKA, m->diska); break;
	case M_LOADB: take_strings(m); if (ASK_FILE(TITLE_DISKB, m->diskb, 1)) set_string(G_DISKB, m->diskb); break;
	case M_LOADTAPE: take_strings(m); if (ASK_FILE(TITLE_TAPE, m->tape, 2)) set_string(G_TAPE, m->tape); break;
	case M_REWIND: rewind_tape(m); break;
	case M_EJECTALL: set_string(G_CART, ""); set_string(G_DISKA, ""); set_string(G_DISKB, ""); set_string(G_TAPE, ""); break;
	case M_KEYS: Sys_ShowPicture(mscr, "PROGDIR:Keyboard.iff"); redraw_after_picture(m); break;
	case M_SHOT: if (m->can_continue) return SYS_MENU_SHOT; status("Screenshot: nothing is running yet."); break;
	case M_SAVE: return SYS_MENU_SAVE;
	case M_SSAVE1: case M_SSAVE2: case M_SSAVE3: case M_SSAVE4:
		if (!m->can_continue) { status("Save state: nothing is running yet (Power ON a game)."); break; }
		m->state_slot = id - M_SSAVE1 + 1;
		return SYS_MENU_SAVESTATE;
	case M_SLOAD1: case M_SLOAD2: case M_SLOAD3: case M_SLOAD4:
		if (!m->can_continue) { status("Load state: Power ON the game first, then load its state."); break; }
		m->state_slot = id - M_SLOAD1 + 1;
		return SYS_MENU_LOADSTATE;
	case M_SAVEGAME: return SYS_MENU_SAVEGAME;
	case M_FORGETGAME:
		if (m->game_prefs == 2) { status("These settings come from Games.db: Save for game overrides them."); break; }
		if (m->game_prefs) return SYS_MENU_FORGETGAME;
		status("This cartridge has no game settings.");
		break;
	case M_QUIT: return SYS_MENU_QUIT;
#ifdef SOUNDMENU
	case M_SOUND: m->sound = checked; m->hdmifail = 0; m->ahifail = 0; break;
	case M_OUTPAULA: case M_OUTAHI: sound_output(m, id == M_OUTAHI); break;
	case M_AHIPICK: ahimode_pick(m); break;
	case M_AHIAUTO: ahimode_auto(m); break;
#else
	case M_SOUND: m->sound = checked; m->hdmifail = 0; break;
#endif
#ifdef SOUNDMENU
	case M_HIRES: m->hires = checked;   /* say what it does (z00p, 14 Dec 2026) */
		status(checked ? "Hires: sharp 80-column text (CPC mode 2); slower, so not for games."
		               : "Hires off: the normal screen for games (80-column text is squeezed).");
		break;
#else
	case M_HIRES: m->hires = checked; break;
#endif
	case M_TALL: m->tall = checked; break;
	case M_WIDE: m->wide = checked; break;
	case M_RTG: rtg_set(m, checked); m->hdmifail = 0;
		return MENU_REOPEN;
	case M_SCAN0: case M_SCAN1: case M_SCAN2: case M_SCAN3: case M_SCAN4: case M_SCAN5: case M_SCAN6:
		scan_set(m, id - M_SCAN0);
		break;
	case M_DISKWRITE: m->diskwrite = checked;
		status(checked ? "Disks: changes are written back to the .dsk files." : "Disks: changes are kept until Power ON or Exit only.");
		break;
	case M_FASTTAPE: m->fasttape = checked;
		status(checked ? "Fast tape: loading runs flat out, picture and sound paused." : "Fast tape off: tapes load at real speed.");
		break;
	case M_TAPESOUND: m->tapesound = checked;
		status(checked ? "Tape sound: you hear the tape while it loads at real speed." : "Tape sound off.");
		break;
	case M_HDMISOUND: m->hdmisound = checked; m->hdmifail = 0;
		status(checked ? "HDMI sound: on the RTG screen, through AHI and emu68hdmi.audio." : "HDMI sound off: Paula.");
		break;
#ifndef NO_USBPADS
	case M_USBPADS: m->usbpads = checked;
		status(checked ? "USB pads on: lowlevel.library ports 2-3 join the joystick." : "USB pads off: only the pad in port 2.");
		break;
#endif
	case M_TONE0: case M_TONE1: case M_TONE2: m->tone = id - M_TONE0;
		tone_status(m->tone);
		break;
	case M_AUTOTAPE: m->autotape = checked;
		status(checked ? "Auto-start tapes: Power ON types RUN\" and presses PLAY." : "Auto-start tapes off: type RUN\" yourself.");
		break;
#ifndef NO_AUTODISK
	case M_AUTODISK: m->autodisk = checked;
		status(checked ? "Auto-start disks: Power ON types RUN\" or |CPM for the disk in A." : "Auto-start disks off: Power ON types nothing, as a real CPC.");
		break;
#endif
	case M_SKIP0: case M_SKIP1: case M_SKIP2: case M_SKIP3: case M_SKIP5: m->skip = skip_values[id - M_SKIP0]; break;
	case M_REF1: case M_REF2: case M_REF3: case M_REF4: m->refresh = id - M_REF1 + 1; break;
	case M_JOY0: case M_JOY1: case M_JOY2: case M_JOY3: m->joykeys = id - M_JOY0; break;
#ifndef NO_CD32KIT
	case M_PAD0: case M_PAD1: case M_PAD2: m->pad = id - M_PAD0; break;
#else
	case M_PAD0: case M_PAD1: m->pad = id - M_PAD0; break;
#endif
#ifndef NO_PAD2
	case M_P2_0: case M_P2_1: case M_P2_2: case M_P2_3: pad2_set(m, id - M_P2_0); break;
#endif
	case M_SPEED50: case M_SPEEDDISP: m->speed = id - M_SPEED50; set_cycle(G_SPEED, m->speed); break;
	case M_VIDAUTO: case M_VIDPAL: case M_VIDNTSC:
		if (m->video != id - M_VIDAUTO) { m->video = id - M_VIDAUTO; if (menu_rtg) { set_cycle(G_VIDEO, m->video); break; } return MENU_REOPEN; }
		break;
	case M_MODEL464: case M_MODEL664: case M_MODEL6128: case M_MODELPLUS: case M_MODELGX:
		set_model(m, id - M_MODEL464); set_cycle(G_MODEL, m->model); break;
	}
	draw_settings(m);
	return -1;
}

void Sys_MenuClose(void) { close_menu(); }

#ifdef MENUTEST   /* test builds (tools/next26/menuload_test.py): MENUTEST=L1,S2,C: what each menu does by itself, after 1 s */
const char *Sys_MenuTest = "";
static int menu_test(struct SysMenu *m)
{
	const char *p = Sys_MenuTest;
	int c = p[0], n = c && p[1] >= '1' && p[1] <= '4' ? p[1] - '0' : 0, id = 0;
	struct Menu *mn; struct MenuItem *it, *su;
	if (!c) return SYS_MENU_QUIT;
	Delay(50);
	while (*p && *p != ',') p++;
	Sys_MenuTest = *p ? p + 1 : p;
	Sys_Log("menutest: %c%d, drives '%s' '%s'", c, n, m->diska, m->diskb);
	switch (c) {
	case 'L': id = M_SLOAD1 + n - 1; break;
	case 'S': id = M_SSAVE1 + n - 1; break;
	case 'X': id = M_SHOT; break;
	case 'C': return m->can_continue ? SYS_MENU_CONTINUE : SYS_MENU_QUIT;
	case 'P': return SYS_MENU_POWER;
	case 'R': return SYS_MENU_RESET;
	case 'E': set_string(G_DISKA, ""); return SYS_MENU_CONTINUE;   /* eject A, Continue */
	case 'D': set_string(G_DISKA, "Arnold:B.dsk"); return -1;   /* disk B chosen, the menu goes on */
	default: return SYS_MENU_QUIT;
	}
	/* the item itself, as picked */
	for (mn = menustrip; mn; mn = mn->NextMenu)
		for (it = mn->FirstItem; it; it = it->NextItem) {
			if ((int)(ULONG)GTMENUITEM_USERDATA(it) == id) return menu_pick(m, it);
			for (su = it->SubItem; su; su = su->NextItem) if ((int)(ULONG)GTMENUITEM_USERDATA(su) == id) return menu_pick(m, su);
		}
	Sys_Log("menutest: no such item");
	return SYS_MENU_QUIT;
}
#endif

int Sys_Menu(struct SysMenu *m)
{
	int result = SYS_MENU_QUIT, done, reopen;
	struct IntuiMessage *msg;
	struct MenuHold old;

	if (!GadToolsBase) GadToolsBase = OpenLibrary((STRPTR)"gadtools.library", 37);
	if (!AslBase) AslBase = OpenLibrary((STRPTR)"asl.library", 37);
	if (!GadToolsBase || !AslBase) return SYS_MENU_QUIT;
	menu_detach(&old);   /* one left open by the last call (a Power ON that failed, Save Prefs on RTG): closed once the new one is up */

	/* a new video mode closes the screen and opens it again in that mode */
	do {
		Sys_VideoMode = video_of(m);
		if (!open_menu(m)) { menu_free(&old); return SYS_MENU_QUIT; }
		menu_free(&old);
		if (Sys_MenuOpenedHook) { void (*h)(void) = Sys_MenuOpenedHook; Sys_MenuOpenedHook = NULL; h(); }
		done = reopen = 0;
		while (!done) {
#ifdef MENUTEST
			if ((result = menu_test(m)) >= 0) break;
			Sys_Log("menutest: the menu went on"); result = SYS_MENU_QUIT; continue;
#endif
			WaitPort(mwin->UserPort);
			while (!done && (msg = GT_GetIMsg(mwin->UserPort))) {
				ULONG cls = msg->Class; UWORD code = msg->Code; MENU_QUAL
				struct Gadget *gd = (struct Gadget *)msg->IAddress;
				GT_ReplyIMsg(msg);
				if (cls == IDCMP_CLOSEWINDOW) { result = SYS_MENU_QUIT; done = 1; }
				else if (cls == IDCMP_REFRESHWINDOW) { GT_BeginRefresh(mwin); draw_frame(m); GT_EndRefresh(mwin, TRUE); }
				else if (cls == IDCMP_MENUPICK) {
					UWORD sel = code;
					while (sel != MENUNULL && !done) {
						struct MenuItem *item = ItemAddress(menustrip, sel);
						int r;
						if (!item) break;
						r = menu_pick(m, item);
						if (r == MENU_REOPEN) { reopen = 1; done = 1; }
						else if (r >= 0) { result = r; done = 1; }
						sel = item->NextSelect;
					}
					if (menus_dirty) { menus_dirty = 0; if (!done) refresh_menus(m); }
				}
				else if (cls == IDCMP_RAWKEY) {
					if (Sys_MenuKeyLog) { if (!mkeylog) mkeylog = fopen("PROGDIR:menukeys.log", "w"); if (mkeylog) { fprintf(mkeylog, "%02x\n", code); fflush(mkeylog); } }
					/* Shortcuts (rawkeys): Help/C Continue, P Power ON, R Reset, Q Quit,
					 * S Save Prefs, G Save for game, D RTG screen on/off, N next RTG scanlines, L Load cartridge, E Edit key map, K Keyboard picture, X Screenshot
					 * (M RTG mode: Pick mode..., 29 Nov 2026). */
					MENU_KEY switch (code) {
					case 0x5f: case 0x33: if (m->can_continue) { result = SYS_MENU_CONTINUE; done = 1; } break;
					case 0x19: result = SYS_MENU_POWER; done = 1; break;
					case 0x13: result = SYS_MENU_RESET; done = 1; break;
					case 0x10: result = SYS_MENU_QUIT; done = 1; break;
					case 0x21: result = SYS_MENU_SAVE; done = 1; break;
					case 0x32: if (m->can_continue) { result = SYS_MENU_SHOT; done = 1; } break;
					case 0x12: edit_keymap(m); if (menus_dirty) { menus_dirty = 0; refresh_menus(m); } break;
					case 0x24: result = SYS_MENU_SAVEGAME; done = 1; break;
#ifndef SOUNDMENU   /* D: the RTG screen; with the Sound menu the icon chooses the screen */
					case 0x22: rtg_set(m, !m->rtg); reopen = 1; done = 1; break;
#endif
					case 0x36: scan_set(m, (m->scan + 1) % SYS_SCANS); refresh_menus(m); draw_settings(m); break;   /* N: next RTG scanlines */
					case 0x28: take_strings(m); if (ASK_FILE("Insert cartridge (.cpr)", m->cart, 0)) set_string(G_CART, m->cart); break;   /* L: Load cartridge */   /* D: the RTG screen (Display menu) */
					case 0x27: Sys_ShowPicture(mscr, "PROGDIR:Keyboard.iff"); redraw_after_picture(m); break;
#ifndef NO_RTGMODE
					case 0x37: if (m->rtg) { rtgmode_pick(); menus_dirty = 0; refresh_menus(m); } break;   /* M: RTG mode, Pick mode... */
#endif
					}
				}
				else if (cls == IDCMP_GADGETUP) {
					switch (gd->GadgetID) {
					case G_CARTLOAD: take_strings(m); if (ASK_FILE("Insert cartridge (.cpr)", m->cart, 0)) set_string(G_CART, m->cart); break;
					case G_DISKALOAD: take_strings(m); if (ASK_FILE(TITLE_DISKA, m->diska, 1)) set_string(G_DISKA, m->diska); break;
					case G_DISKBLOAD: take_strings(m); if (ASK_FILE(TITLE_DISKB, m->diskb, 1)) set_string(G_DISKB, m->diskb); break;
					case G_CARTEJECT: set_string(G_CART, ""); break;
					case G_DISKAEJECT: set_string(G_DISKA, ""); break;
					case G_DISKBEJECT: set_string(G_DISKB, ""); break;
					case G_TAPELOAD: take_strings(m); if (ASK_FILE(TITLE_TAPE, m->tape, 2)) set_string(G_TAPE, m->tape); break;
					case G_TAPEEJECT: set_string(G_TAPE, ""); break;
					case G_TAPEREW: rewind_tape(m); break;
					case G_POWER: result = SYS_MENU_POWER; done = 1; break;
					case G_CONTINUE: if (m->can_continue) { result = SYS_MENU_CONTINUE; done = 1; } break;
					case G_RESET: result = SYS_MENU_RESET; done = 1; break;
					case G_QUIT: result = SYS_MENU_QUIT; done = 1; break;
					case G_MODEL: set_model(m, code < SYS_MODELS ? code : SYS_MODEL_PLUS); refresh_menus(m); break;
					case G_SPEED:
						m->speed = code ? 1 : 0; refresh_menus(m);
						status(m->speed ? "Game speed: follows the display (60 Hz: 20% fast)." : "Game speed: the CPC's 50 Hz on any display.");
						break;
					case G_VIDEO: if (code <= 2 && code != video_of(m)) { m->video = code; if (!menu_rtg) { reopen = 1; done = 1; } } break;
#ifndef NO_BIGMENU
#ifndef NO_RTGMODE
					case G_RTGMODE:   /* 1 Pick mode..., 2 Automatic (Shift-click), 0 the mode itself */
						if (code == 1) rtgmode_pick(); else if (code == 2) rtgmode_auto(); else rtgmode_shown();
						menus_dirty = 0; refresh_menus(m); break;
#endif
					case G_SCAN: scan_set(m, code); refresh_menus(m); break;
					case G_SKIP: m->skip = skip_values[code <= 4 ? code : 0]; refresh_menus(m); break;
					case G_REFRESH: m->refresh = (code <= 3 ? code : 0) + 1; refresh_menus(m); break;
					case G_JOY: {   /* Control: Joy keys */
						static const char *const jt[4] = { "Joy keys off: the keyboard is the CPC keyboard.",
							"Joy keys: cursors move, Z fire, X fire 2.", "Joy keys: Q A O P move, Space fire, M fire 2.",
							"Joy keys: cursors move, X fire, Z fire 2." };
						m->joykeys = code <= 3 ? code : 0; refresh_menus(m); status(jt[m->joykeys]); break; }
					case G_PAD: {   /* Control: Pad 1, the pad in port 2 = CPC joystick 1 */
#if !defined(NO_PORTNAMES) && !defined(NO_PAD2)
						static const char *const pt[3] = { "Joy port (CPC joystick 1): joystick or 2-button pad.",
							"Joy port (CPC joystick 1): CD32 pad.", "Joy port (CPC joystick 1): KTRL CD32+ (try if buttons flicker)." };
#else
						static const char *const pt[3] = { "Pad 1 (port 2, CPC joystick 1): joystick or 2-button pad.",
							"Pad 1 (port 2, CPC joystick 1): CD32 pad.", "Pad 1 (port 2): KTRL CD32+ (try it if CD32 pad buttons flicker)." };
#endif
						m->pad = code <= 2 ? code : 0; refresh_menus(m); status(pt[PAD_IX(m)]); break; }
#ifndef NO_PAD2
					case G_PAD2: pad2_set(m, code); refresh_menus(m); break;   /* Control: Pad 2, port 1 = CPC joystick 2 */
#endif
#endif
					}
				}
			}
		}
		take_strings(m);
		/* 19 Oct 2026 (z00p): the menu screen stays open until the host has opened
		 * the emulation screen in front of it (Sys_MenuClose), so Power ON or
		 * Continue no longer flashes the Workbench for a frame or two */
		if (reopen) menu_detach(&old);   /* freed when the next one is open */
		if (reopen && !m->status[0]) sprintf(m->status, "Video mode: %s.", (char *)video_labels[video_of(m)]);
	} while (reopen);
	return result;
}

void Sys_MenuError(const char *text)
{
	struct EasyStruct es = { sizeof(struct EasyStruct), 0, (STRPTR)"Arnold", (STRPTR)"%s", (STRPTR)"OK" };
	Sys_Log("error: %s", text);
	EasyRequest(mwin, &es, NULL, (ULONG)text);   /* mwin: on the menu's own screen (RTG or AGA); NULL = the default public screen */
}
