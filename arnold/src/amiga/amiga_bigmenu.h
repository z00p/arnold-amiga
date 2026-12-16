/* Arnold on AmigaOS: the big RTG menu (1920x1080 / 1280x720, 27 Nov 2026).
 * The menu's layout stays in 640-wide "layout pixels"; on the big screen every
 * position and size is multiplied by whole numbers (Big_SX across, Big_SY down)
 * where it reaches Intuition, GadTools or graphics. On the classic menu both are 1.
 * With NO_BIGMENU the macros give back 2.1.1's expressions unchanged. */
#ifndef AMIGA_BIGMENU_H
#define AMIGA_BIGMENU_H

#ifndef NO_BIGMENU
#include <graphics/text.h>
#include <graphics/gfx.h>
extern int Big_On;            /* the menu screen open now is the big one */
extern int Big_SX, Big_SY;    /* its scale (1, 1 on any other menu screen) */
extern int Big_DX;            /* across it is Big_SX / Big_DX (720: 3 / 2, the 4:3 middle) */
extern int Big_Base;          /* the big font's baseline row in screen pixels */
#define BX(n) ((n) * Big_SX / Big_DX)
#ifndef NO_WIDEMENU
/* the font's, the logo's and the pictures' scale across: the 4:3 area's (1080: 2, 720: 3 / 2), also
 * when the layout fills the width of a widescreen mode (Big_SX 3 or 2), so they keep their shape and
 * sit centred in their wider places (15 Dec 2026) */
extern int Big_FX, Big_FDX;
#define FXN(n) ((n) * Big_FX / Big_FDX)
#endif
#define BY(n) ((n) * Big_SY)
/* text: the layout puts a baseline 6 rows under the top of topaz 8's cell; on the big screen that
 * cell's top is scaled and the big font's own baseline added, so any font sits right in it */
#define BYB(n) (Big_On ? ((n) - 6) * Big_SY + Big_Base : (n))
#define TXB(rp) (Big_On ? 6 : (rp)->TxBaseline)       /* the font's baseline in layout pixels */

/* the big mode for Sys_BigMenu's choice: ModeID (0 none), its size, the OpenScreen depth;
 * sets Big_SX / Big_SY for it (the caller puts them back to 1 if the screen doesn't open) */
unsigned long Big_FindMode(int choice, int skip, int *w, int *h, int *depth);
/* the Pixel font for Big_SX x Big_SY (topaz 8 blown up if there's none), added to the system (NULL: failed) */
struct TextAttr *Big_Font(void);
#ifndef NO_FONTLEFT
/* the fonts and marks freed (also at exit); a font still open somewhere is logged and left */
void Big_FreeFonts(void);
#endif
/* the menu's checkmark and Amiga-key images to match the font (ink, paper: pens 0-3), NULL: the system's */
struct Image *Big_Mark(int key, int ink, int paper);
/* the logo redrawn at Big_SX x Big_SY: runs of (pen, x, y, length) in screen pixels, NULL: none */
const unsigned short (*Big_Logo(int *n))[4];
/* the big screen's sides left and right of the 4:3 middle in a dark grey (nothing when the layout fills it) */
struct Screen;
void Big_Sides(struct Screen *s, int left, int width);
/* the big screen's title bar close / depth gadgets, drawn to the font's scale (Intuition's are thin
 * slivers there): open the window without its own, then Big_TitleGadgets; Big_TitleFree after
 * CloseWindow. Big_TitleWidth: a gadget's width for a title bar h high (the title needs room). */
struct Window;
void Big_TitleGadgets(struct Window *win, int close, int depth);
void Big_TitleFree(struct Window *win);
int Big_TitleWidth(int h);
/* a copy of a planar bitmap Big_SX x Big_SY times the size (NULL: no memory) */
struct BitMap *Big_ScaleBitMap(struct BitMap *bm, int w, int h, int depth);

/* tags for the pull-downs' tick and Amiga-key images (none when they aren't there), in pens ink
 * and paper: into LayoutMenus and into the menu window's OpenWindowTags, before their last tags */
#define BIG_MENUTAGS(ink, paper) \
	Big_Mark(0, ink, paper) ? GTMN_Checkmark : TAG_IGNORE, (ULONG)Big_Mark(0, ink, paper), \
	Big_Mark(1, ink, paper) ? GTMN_AmigaKey : TAG_IGNORE, (ULONG)Big_Mark(1, ink, paper),
#define BIG_WINTAGS(ink, paper) \
	Big_Mark(0, ink, paper) ? WA_Checkmark : TAG_IGNORE, (ULONG)Big_Mark(0, ink, paper), \
	Big_Mark(1, ink, paper) ? WA_AmigaKey : TAG_IGNORE, (ULONG)Big_Mark(1, ink, paper),

/* a window's own close / depth gadget flag: off on the big screen (Big_TitleGadgets adds big ones) */
#define BIG_SYSGAD(v) (Big_On ? FALSE : (v))

/* amiga_bigdata.c (tools/bigmenu/make_bigdata.py): per scale, the "RMF1" font and "RMM1" marks blobs
 * and the logo's runs; ends with sx 0 */
struct BigData { int sx, sy; const unsigned char *font, *mark; const unsigned short (*logo)[4]; int logoruns; };
extern const struct BigData Big_Data[];
#else
#define BX(n) (n)
#define BY(n) (n)
#define BYB(n) (n)
#define TXB(rp) ((rp)->TxBaseline)
#define BIG_MENUTAGS(ink, paper)
#define BIG_WINTAGS(ink, paper)
#define BIG_SYSGAD(v) v
#endif

#endif
