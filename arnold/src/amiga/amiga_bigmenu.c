/* Arnold on AmigaOS: the big RTG menu (27 Nov 2026). The menu opens in the HDMI
 * output's own size (1920x1080, else 1280x720) in a true-colour mode, so the
 * VideoCore card shows it pixel for pixel instead of scaling a small CLUT screen,
 * and the 640-wide layout is drawn at whole-number scales (amiga_bigmenu.h):
 *   1080: 2 across, 4 down (the AGA PAL hires menu's own shape), in the 4:3 area
 *   720:  1.5 across, 3 down, in the 4:3 middle (960 wide; 28 Nov 2026)
 *   WIDE (test choice): 3 across, 4 down at 1080, the full width
 * 15 Dec 2026 (NO_WIDEMENU: as above): on a widescreen mode the layout fills the whole width
 * (3 across at 1080, 2 at 720; down as before), with the 4:3 area's font, logo, marks and
 * keyboard pictures centred in their wider places; BIGMENU=4:3 gives the centred 4:3 area.
 * The font (28 Nov 2026) is z00p's hand-drawn Pixel face drawn for each cell size
 * (amiga_bigdata.c), built here and added to the system as arnold<w>x<h>.font, with
 * the pull-downs' tick and Amiga-key images to match; nothing is read from disk.
 * Without data for a scale, topaz 8 from the ROM with every bit repeated.
 * Any failure gives the classic menu (amiga_menu.c). */
#ifndef NO_BIGMENU
#include <exec/types.h>
#include <exec/memory.h>
#include <graphics/text.h>
#include <graphics/gfx.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <intuition/classes.h>
#include <intuition/classusr.h>
#include <intuition/imageclass.h>
#include <intuition/gadgetclass.h>
#include <proto/intuition.h>
#include <clib/alib_protos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "amiga_sys.h"
#include "amiga_bigmenu.h"
#include "rtgfw/src/rtgfw.h"

int Big_On, Big_SX = 1, Big_SY = 1, Big_DX = 1, Big_Base = 6;
#ifndef NO_WIDEMENU
int Big_FX = 1, Big_FDX = 1;

static const struct BigData *big_data(void)
{
	const struct BigData *d;
	for (d = Big_Data; d->sx; d++) if (d->sx == Big_FX && d->sy == Big_SY) return d;
	return NULL;
}
#else
static const struct BigData *big_data(void)
{
	const struct BigData *d;
	for (d = Big_Data; d->sx; d++) if (d->sx == Big_SX && d->sy == Big_SY) return d;
	return NULL;
}
#endif
/* the font's and the pictures' scale across (the 4:3 area's; NO_WIDEMENU: the layout's) */
#ifndef NO_WIDEMENU
#define BIG_FSX Big_FX
#define BIG_FDX Big_FDX
#else
#define BIG_FSX Big_SX
#define BIG_FDX Big_DX
#endif
static unsigned be16(const unsigned char *p) { return (unsigned)p[0] << 8 | p[1]; }
#define BIG_SIDEPEN 16   /* the sides' pen: the menu uses 0-15 */
#ifndef NO_WIDEMENU
int Sys_BigMenu = 1;   /* BIGMENU=: 0 classic, 1 big (1080, else 720; the full width), 2 720 only, 3 wide (= 1), 4 the 4:3 area (1080, else 720) */
#else
int Sys_BigMenu = 1;   /* BIGMENU= / bigmenu=: 0 classic, 1 big (1080, else 720), 2 720 only, 3 wide (1080 3x4, else 720) */
#endif

int Sys_ParseBigMenu(const char *v)
{
	if (!v || !*v) return 1;   /* a bare BIGMENU means on */
	if (!strcmp(v, "0") || !stricmp(v, "OFF") || !stricmp(v, "CLASSIC")) return 0;
	if (!strcmp(v, "1") || !stricmp(v, "ON") || !stricmp(v, "BIG") || !strcmp(v, "1080")) return 1;
	if (!strcmp(v, "720") || !strcmp(v, "2")) return 2;
	if (!stricmp(v, "WIDE") || !strcmp(v, "3")) return 3;
#ifndef NO_WIDEMENU
	if (!strcmp(v, "4:3") || !strcmp(v, "43") || !strcmp(v, "4")) return 4;
#endif
	return -1;
}
#ifndef NO_WIDEMENU
const char *const Sys_BigMenuWords[5] = { "0", "1", "720", "wide", "4:3" };
#else
const char *const Sys_BigMenuWords[4] = { "0", "1", "720", "wide" };
#endif

unsigned long Big_FindMode(int choice, int k, int *w, int *h, int *depth)
{
	enum { MAXMODES = 2048 };
	static const int sizes[3][2] = { { 1920, 1080 }, { 1280, 720 }, { 0, 0 } };
	int first = choice == 2 ? 1 : 0, sz = first + k, n, i, best = -1, rank = 0;
	RtgModeInfo *m;
	unsigned long id;
	if (sz > 1 || !Sys_RtgAvailable()) return 0;
	m = AllocVec(MAXMODES * sizeof(RtgModeInfo), MEMF_ANY);
	if (!m) return 0;
	n = rtg_x_modes(m, MAXMODES);
	for (i = 0; i < n; i++) {
		int r;
		if (m[i].w != sizes[sz][0] || m[i].h != sizes[sz][1] || m[i].fmt == RTG_FMT_CLUT8) continue;
		/* true colour first (the VideoCore's unity path; the test A1200 has 1080 only at 32 bits) */
		r = m[i].depth == 32 ? 4 : m[i].depth == 24 ? 3 : m[i].depth == 16 ? 2 : m[i].depth == 15 ? 1 : 0;
		if (r > rank) { rank = r; best = i; }
	}
	if (best < 0) { FreeVec(m); Sys_Log("menu: big: no %dx%d true-colour or hi-colour RTG mode", sizes[sz][0], sizes[sz][1]); return 0; }
	*w = m[best].w; *h = m[best].h;
	*depth = m[best].depth == 32 ? 24 : m[best].depth;   /* P96 opens its 32-bit modes as depth 24 (OpenScreen refuses 32) */
	id = m[best].id;
	Sys_Log("menu: big: mode %08lx %dx%d, %d bits (%s)", id, *w, *h, (int)m[best].depth, m[best].name);
	FreeVec(m);
	Big_DX = 1;
#ifndef NO_WIDEMENU
	/* down, the font and the pictures: the 4:3 area's; across: the 4:3 area with BIGMENU=4:3 (or a
	 * mode no wider than 4:3), else the screen's whole width (3 at 1080, 2 at 720) */
	if (*h >= 1080) { Big_FX = 2; Big_FDX = 1; Big_SY = 4; }
	else { Big_FX = 3; Big_FDX = 2; Big_SY = 3; }
	Big_SX = Big_FX; Big_DX = Big_FDX;
	if (choice != 4 && *w * 3 > *h * 4 && *w / 640 * Big_FDX > Big_FX) { Big_SX = *w / 640; Big_DX = 1; }
#else
	if (*h >= 1080) { Big_SX = choice == 3 ? 3 : 2; Big_SY = 4; }
	else if (choice == 3) { Big_SX = 2; Big_SY = 3; }   /* Wide at 720: the full width */
	else { Big_SX = 3; Big_DX = 2; Big_SY = 3; }        /* 720: the 4:3 middle */
#endif
	return id;
}

/* The fonts built so far (one per scale), freed at exit when nobody has them open, and the marks */
#ifndef NO_FONTLEFT
struct BigFont { int sx, sy, own; struct TextFont *tf; struct TextAttr ta; char name[24]; };
#else
struct BigFont { int sx, sy; struct TextFont *tf; struct TextAttr ta; char name[24]; };
#endif
static struct BigFont fonts[3];
static int nfonts;
struct BigMark { const struct BigData *d; struct Image *img[2]; };
static struct BigMark marks[3];
static int nmarks;

#ifndef NO_FONTLEFT
/* 15 Dec 2026 (A1200: the second run of an evening got the 720 menu, "the font isn't found again
 * by name"): a font still open somewhere at exit stays in the system list, and the next run's
 * OpenFont found that one instead of its own. Now the leftover is logged here (before the log
 * closes: Big_FreeFonts) and Big_Font takes a leftover of the same name, size and glyphs over
 * making its own (BigFont.own = 0: only closed again, never freed by us). NO_FONTLEFT: as 2.2. */
static void free_fonts(void)
{
	int i;
	for (i = 0; i < nmarks; i++) {
		if (marks[i].img[0]) FreeVec(marks[i].img[0]);
		if (marks[i].img[1]) FreeVec(marks[i].img[1]);
	}
	nmarks = 0;
	for (i = 0; i < nfonts; i++) {
		struct TextFont *tf = fonts[i].tf;
		int acc;
		if (!tf) continue;
		fonts[i].tf = NULL;
		if (!fonts[i].own) { CloseFont(tf); continue; }   /* an earlier run's: ours only to close */
		Forbid();
		acc = tf->tf_Accessors;
		if (acc == 0) {
			RemFont(tf);
			Permit();
			StripFont(tf);
			FreeVec(tf);
		} else {
			Permit();   /* still open somewhere: it has to stay */
			Sys_Log("menu: big: font %s still open %d time(s) at exit: left in the system list", fonts[i].name, acc);
		}
	}
	nfonts = 0;
}
void Big_FreeFonts(void) { free_fonts(); }
#else
static void free_fonts(void)
{
	int i;
	for (i = 0; i < nmarks; i++) {
		if (marks[i].img[0]) FreeVec(marks[i].img[0]);
		if (marks[i].img[1]) FreeVec(marks[i].img[1]);
	}
	nmarks = 0;
	for (i = 0; i < nfonts; i++) {
		struct TextFont *tf = fonts[i].tf;
		if (!tf) continue;
		Forbid();
		if (tf->tf_Accessors == 0) {
			RemFont(tf);
			Permit();
			StripFont(tf);
			FreeVec(tf);
		} else Permit();   /* still open somewhere: it has to stay */
		fonts[i].tf = NULL;
	}
}

#endif

/* topaz 8 with each bit repeated sx times across and each row sy times down */
static struct TextFont *scale_font(struct TextFont *s, int sx, int sy, const char *name)
{
	int nch = s->tf_HiChar - s->tf_LoChar + 2, mod = s->tf_Modulo * sx, rows = s->tf_YSize * sy, i, r, b;
	ULONG size = sizeof(struct TextFont) + 32 + nch * 4 + 2 * nch * 2 + (ULONG)mod * rows;
	UBYTE *mem = AllocVec(size, MEMF_CHIP | MEMF_CLEAR), *p;
	struct TextFont *tf;
	ULONG *loc, *sloc = (ULONG *)s->tf_CharLoc;
	if (!mem) return NULL;
	tf = (struct TextFont *)mem;
	p = mem + sizeof(struct TextFont);
	strcpy((char *)p, name);
	tf->tf_Message.mn_Node.ln_Name = (char *)p;
	tf->tf_Message.mn_Node.ln_Type = NT_FONT;
	tf->tf_Message.mn_Length = sizeof(struct TextFont);
	p += 32;
	tf->tf_YSize = rows;
	tf->tf_Style = s->tf_Style;
	tf->tf_Flags = (s->tf_Flags & ~(FPF_ROMFONT | FPF_DISKFONT | FPF_REMOVED)) | FPF_DESIGNED;
	tf->tf_XSize = s->tf_XSize * sx;
	tf->tf_Baseline = (s->tf_Baseline + 1) * sy - 1;
	tf->tf_BoldSmear = s->tf_BoldSmear * sx;
	tf->tf_LoChar = s->tf_LoChar;
	tf->tf_HiChar = s->tf_HiChar;
	tf->tf_Modulo = mod;
	loc = (ULONG *)p; p += nch * 4;
	for (i = 0; i < nch; i++) loc[i] = ((sloc[i] >> 16) * sx) << 16 | ((sloc[i] & 0xffff) * sx);
	tf->tf_CharLoc = loc;
	if (s->tf_CharSpace) {
		WORD *sp = (WORD *)p, *ss = (WORD *)s->tf_CharSpace;
		for (i = 0; i < nch; i++) sp[i] = ss[i] * sx;
		tf->tf_CharSpace = sp;
	}
	p += nch * 2;
	if (s->tf_CharKern) {
		WORD *kp = (WORD *)p, *ks = (WORD *)s->tf_CharKern;
		for (i = 0; i < nch; i++) kp[i] = ks[i] * sx;
		tf->tf_CharKern = kp;
	}
	p += nch * 2;
	p = (UBYTE *)(((ULONG)p + 3) & ~3UL);
	tf->tf_CharData = p;
	for (r = 0; r < s->tf_YSize; r++) {
		const UBYTE *src = (const UBYTE *)s->tf_CharData + r * s->tf_Modulo;
		UBYTE *dst = p + (ULONG)r * sy * mod;
		for (b = 0; b < s->tf_Modulo * 8; b++)
			if (src[b >> 3] & (0x80 >> (b & 7))) {
				int x = b * sx, e = x + sx;
				for (; x < e; x++) dst[x >> 3] |= 0x80 >> (x & 7);
			}
		for (i = 1; i < sy; i++) memcpy(dst + i * mod, dst, mod);
	}
	return tf;
}

/* the Pixel font from its "RMF1" blob (big-endian): ysize, xsize, baseline (words), lochar, hichar
 * (bytes), modulo (word), CharLoc longs (offset << 16 | width) for lochar..hichar and the
 * not-a-character glyph, then ysize rows of modulo bytes. Fixed width, no spacing or kerning. */
static struct TextFont *pixel_font(const unsigned char *b, const char *name)
{
	int ys, lo, hi, mod, nch, i;
	ULONG data;
	UBYTE *mem, *p;
	struct TextFont *tf;
	ULONG *loc;
	if (!b || memcmp(b, "RMF1", 4)) return NULL;
	ys = be16(b + 4); lo = b[10]; hi = b[11]; mod = be16(b + 12);
	if (hi < lo) return NULL;
	nch = hi - lo + 2;
	data = (ULONG)mod * ys;
	mem = AllocVec(sizeof(struct TextFont) + 32 + nch * 4 + 4 + data, MEMF_CHIP | MEMF_CLEAR);
	if (!mem) return NULL;
	tf = (struct TextFont *)mem;
	p = mem + sizeof(struct TextFont);
	strcpy((char *)p, name);
	tf->tf_Message.mn_Node.ln_Name = (char *)p;
	tf->tf_Message.mn_Node.ln_Type = NT_FONT;
	tf->tf_Message.mn_Length = sizeof(struct TextFont);
	p += 32;
	tf->tf_YSize = ys;
	tf->tf_Style = FS_NORMAL;
	tf->tf_Flags = FPF_DESIGNED;
	tf->tf_XSize = be16(b + 6);
	tf->tf_Baseline = be16(b + 8);
	tf->tf_BoldSmear = 1;
	tf->tf_LoChar = lo;
	tf->tf_HiChar = hi;
	tf->tf_Modulo = mod;
	loc = (ULONG *)p; p += nch * 4;
	for (i = 0; i < nch; i++) loc[i] = (ULONG)be16(b + 14 + i * 4) << 16 | be16(b + 16 + i * 4);
	tf->tf_CharLoc = loc;
	p = (UBYTE *)(((ULONG)p + 3) & ~3UL);
	memcpy(p, b + 14 + nch * 4, data);
	tf->tf_CharData = p;
	return tf;
}

#ifndef NO_FONTLEFT
/* the same font in two lists: name, size, flags, characters and glyphs */
static int same_font(const struct TextFont *a, const struct TextFont *b)
{
	int nch = a->tf_HiChar - a->tf_LoChar + 2;
	if (a->tf_YSize != b->tf_YSize || a->tf_XSize != b->tf_XSize || a->tf_Baseline != b->tf_Baseline
	 || a->tf_LoChar != b->tf_LoChar || a->tf_HiChar != b->tf_HiChar || a->tf_Modulo != b->tf_Modulo
	 || a->tf_Style != b->tf_Style || (a->tf_Flags & (FPF_ROMFONT | FPF_DISKFONT | FPF_PROPORTIONAL)) != (b->tf_Flags & (FPF_ROMFONT | FPF_DISKFONT | FPF_PROPORTIONAL))
	 || !a->tf_CharLoc || !b->tf_CharLoc || !a->tf_CharData || !b->tf_CharData
	 || (a->tf_CharSpace != NULL) != (b->tf_CharSpace != NULL) || (a->tf_CharKern != NULL) != (b->tf_CharKern != NULL)) return 0;
	return !memcmp(a->tf_CharLoc, b->tf_CharLoc, nch * 4)
		&& !memcmp(a->tf_CharData, b->tf_CharData, (ULONG)a->tf_Modulo * a->tf_YSize);
}

/* f->tf is built, not yet added. A font of f->name already in the system list (an earlier run left
 * it, still open somewhere): the same one is used (kept open until exit; ours freed), a different one
 * makes ours take another name. 1: f is the leftover now (f->ta set). */
static int leftover(struct BigFont *f)
{
	struct TextAttr ta;
	struct TextFont *t;
	int n;
	for (n = 2; n < 10; n++) {
		ta.ta_Name = (STRPTR)f->name; ta.ta_YSize = f->tf->tf_YSize; ta.ta_Style = f->tf->tf_Style; ta.ta_Flags = FPF_DESIGNED;
		t = OpenFont(&ta);
		if (!t) return 0;
		if (!t->tf_Message.mn_Node.ln_Name || stricmp(t->tf_Message.mn_Node.ln_Name, f->name) || t->tf_YSize != f->tf->tf_YSize) {
			CloseFont(t);   /* none of that name and size */
			return 0;
		}
		if (same_font(t, f->tf)) {
			Sys_Log("menu: big: font %s left by an earlier run: used again", f->name);
			FreeVec(f->tf);   /* never added: nothing else knows it */
			f->tf = t; f->own = 0;   /* open until exit (free_fonts closes it) */
			f->ta = ta; f->ta.ta_Name = (STRPTR)f->name;
			Big_Base = t->tf_Baseline;
			return 1;
		}
		CloseFont(t);
		/* another font of that name: ours gets the next name ("arnold16x32.font" -> "arnold16x32_2.font") */
		{
			char *dot = strrchr(f->name, '.');
			char *us = strrchr(f->name, '_');
			if (us && dot && us < dot) *us = 0; else if (dot) *dot = 0;
			sprintf(f->name + strlen(f->name), "_%d.font", n);
			strcpy((char *)f->tf->tf_Message.mn_Node.ln_Name, f->name);
		}
		Sys_Log("menu: big: another font of that name is in the system: ours is %s", f->name);
	}
	return 0;
}
#endif

struct TextAttr *Big_Font(void)
{
	static struct TextAttr topaz = { (STRPTR)"topaz.font", 8, 0, 0 };
	const struct BigData *d = big_data();
	struct TextFont *s, *t;
	struct BigFont *f;
	int i;
	for (i = 0; i < nfonts; i++)
		if (fonts[i].sx == BIG_FSX && fonts[i].sy == Big_SY) {
			if (fonts[i].tf) { Big_Base = fonts[i].tf->tf_Baseline; return &fonts[i].ta; }
			return NULL;
		}
	if (nfonts >= 3) return NULL;
	f = &fonts[nfonts++];
	f->sx = BIG_FSX; f->sy = Big_SY; f->tf = NULL;
	if (nfonts == 1) atexit(free_fonts);
	if (d && (f->tf = pixel_font(d->font, "")) != NULL) {
		sprintf(f->name, "arnold%dx%d.font", (int)f->tf->tf_XSize, (int)f->tf->tf_YSize);
		strcpy((char *)f->tf->tf_Message.mn_Node.ln_Name, f->name);
	} else {
		sprintf(f->name, "arnold%dbig%d.font", BIG_FSX, Big_SY);
		s = OpenFont(&topaz);
		if (!s) { Sys_Log("menu: big: topaz 8 not found"); return NULL; }
		if (s->tf_YSize != 8 || !s->tf_CharLoc || !s->tf_CharData) { CloseFont(s); Sys_Log("menu: big: topaz 8 is not usable"); return NULL; }
		f->tf = scale_font(s, BIG_FSX, Big_SY, f->name);
		CloseFont(s);
	}
	if (!f->tf) { Sys_Log("menu: big: no memory for the font"); return NULL; }
#ifndef NO_FONTLEFT
	f->own = 1;
	if (leftover(f)) return &f->ta;
#endif
	AddFont(f->tf);
	f->ta.ta_Name = (STRPTR)f->name; f->ta.ta_YSize = f->tf->tf_YSize; f->ta.ta_Style = f->tf->tf_Style; f->ta.ta_Flags = FPF_DESIGNED;
	t = OpenFont(&f->ta);   /* check that it's the one found by name */
	if (t != f->tf) {
		if (t) CloseFont(t);
		Sys_Log("menu: big: the font isn't found again by name");
		Forbid(); RemFont(f->tf); Permit(); StripFont(f->tf); FreeVec(f->tf); f->tf = NULL;
		return NULL;
	}
	CloseFont(t);
	Sys_Log("menu: big: font %s %dx%d", f->name, (int)f->tf->tf_XSize, (int)f->tf->tf_YSize);
	Big_Base = f->tf->tf_Baseline;
	return &f->ta;
}

/* one mark from the "RMM1" blob (width, height, modulo words, then the rows, 1 = ink) as a
 * 2-plane Image in pens ink and paper (as AmiGameBoy's big menu: BARDETAILPEN on BARBLOCKPEN) */
static struct Image *make_mark(const unsigned char *b, int ink, int paper)
{
	int w = be16(b), h = be16(b + 2), mod = be16(b + 4), pl, i;
	ULONG plane = (ULONG)mod * h;
	struct Image *img;
	UBYTE *data;
	if (!w || !h || mod & 1) return NULL;
	img = AllocVec(sizeof(struct Image) + 4 + 2 * plane, MEMF_CHIP | MEMF_CLEAR);
	if (!img) return NULL;
	data = (UBYTE *)(((ULONG)(img + 1) + 3) & ~3UL);
	for (pl = 0; pl < 2; pl++) {
		UBYTE p = paper >> pl & 1 ? 0xff : 0, x = (ink >> pl & 1 ? 0xff : 0) ^ p;
		for (i = 0; i < (int)plane; i++) data[pl * plane + i] = (b[6 + i] & x) ^ p;
	}
	img->Width = w; img->Height = h; img->Depth = 2;
	img->ImageData = (UWORD *)data;
	img->PlanePick = 3;
	return img;
}

struct Image *Big_Mark(int key, int ink, int paper)
{
	const struct BigData *d = big_data();
	const unsigned char *b;
	struct BigMark *k = NULL;
	int i;
	if (!d || !d->mark || memcmp(d->mark, "RMM1", 4) || ink < 0 || ink > 3 || paper < 0 || paper > 3) return NULL;
	for (i = 0; i < nmarks; i++) if (marks[i].d == d) k = &marks[i];
	if (!k) {
		if (nmarks >= 3) return NULL;
		k = &marks[nmarks++];
		k->d = d;
		b = d->mark + 4;
		k->img[0] = make_mark(b, ink, paper);
		b += 6 + be16(b + 4) * be16(b + 2);
		k->img[1] = make_mark(b, ink, paper);
		if (nfonts == 0) atexit(free_fonts);
	}
	return k->img[key ? 1 : 0];
}

const unsigned short (*Big_Logo(int *n))[4]
{
	const struct BigData *d = big_data();
	if (!d || !d->logo) return NULL;
	*n = d->logoruns;
	return d->logo;
}

void Big_Sides(struct Screen *s, int left, int width)
{
	struct RastPort *rp = &s->RastPort;
	int top = s->BarHeight + 1, right = left + width;
	if (left <= 0 && right >= s->Width) return;
	/* AmiGameBoy's big menu's sides: $1c1c1c. The menu screen keeps all its pens (no SA_SharePens),
	 * so ObtainBestPen only finds black: a spare pen past the menu's 16 is set instead (true colour:
	 * the pixels keep their colour whatever the pen does later) */
	SetRGB32(&s->ViewPort, BIG_SIDEPEN, 0x1c1c1c1c, 0x1c1c1c1c, 0x1c1c1c1c);
	SetAPen(rp, BIG_SIDEPEN);
	if (left > 0) RectFill(rp, 0, top, left - 1, s->Height - 1);
	if (right < s->Width) RectFill(rp, right, top, s->Width - 1, s->Height - 1);
}

struct BitMap *Big_ScaleBitMap(struct BitMap *bm, int w, int h, int depth)
{
	int W = w * BIG_FSX, H = h * Big_SY, pl, y, x, i;
	struct BitMap *d;
	if (BIG_FDX != 1) return NULL;   /* no whole-number blocks across: the picture stays as it is */
	d = AllocBitMap(W, H, depth, BMF_CLEAR, NULL);
	if (!d) return NULL;
	for (pl = 0; pl < depth; pl++)
		for (y = 0; y < h; y++) {
			const UBYTE *s = bm->Planes[pl] + (LONG)y * bm->BytesPerRow;
			UBYTE *o = d->Planes[pl] + (LONG)y * Big_SY * d->BytesPerRow;
			for (x = 0; x < w; x++)
				if (s[x >> 3] & (0x80 >> (x & 7))) {
					int a = x * BIG_FSX, e = a + BIG_FSX;
					for (; a < e; a++) o[a >> 3] |= 0x80 >> (a & 7);
				}
			for (i = 1; i < Big_SY; i++) memcpy(o + (LONG)i * d->BytesPerRow, o, d->BytesPerRow);
		}
	return d;
}
/* The title bars' close and depth gadgets (28 Nov 2026). Intuition's own (sysiclass) are as tall as
 * the big font's title bar but keep their normal width: thin slivers. On the big screen the menu's
 * windows get their own instead: buttongclass gadgets of the system types (GA_SysGType, V39), with
 * an image drawn here to the font's scale (bevel lines Big_SX across and Big_SY / 2 down). */
struct TBData { int which; };
#define TB_WHICH (TAG_USER + 0x4e01)
static struct IClass *tbclass;
struct TBWin { struct Window *win; Object *img[2], *gad[2]; };
static struct TBWin tbwins[3];

static void tb_rect(struct RastPort *rp, int pen, int x0, int y0, int x1, int y1)
{
	if (x1 < x0 || y1 < y0) return;
	SetAPen(rp, pen);
	RectFill(rp, x0, y0, x1, y1);
}

static void tb_draw(struct IClass *cl, Object *o, struct impDraw *p)
{
	struct Image *im = (struct Image *)o;
	struct TBData *d = INST_DATA(cl, o);
	struct RastPort *rp = p->imp_RPort;
	UWORD *pen = p->imp_DrInfo ? p->imp_DrInfo->dri_Pens : NULL;
	int x0 = im->LeftEdge + p->imp_Offset.X, y0 = im->TopEdge + p->imp_Offset.Y, w = im->Width, h = im->Height;
	int x1 = x0 + w - 1, y1 = y0 + h - 1, lx = (BIG_FSX + BIG_FDX - 1) / BIG_FDX, ly = Big_SY / 2 > 0 ? Big_SY / 2 : 1;
	int st = p->imp_State, sel = st == IDS_SELECTED || st == IDS_INACTIVESELECTED;
	int act = st != IDS_INACTIVENORMAL && st != IDS_INACTIVESELECTED;
	int bg, shine, shadow, ink, cx, cy, s;
	if (!pen) return;
	bg = act ? pen[FILLPEN] : pen[BACKGROUNDPEN];
	shine = pen[SHINEPEN]; shadow = pen[SHADOWPEN];
	ink = sel ? shine : shadow;
	tb_rect(rp, bg, x0, y0, x1, y1);
	/* raised (pressed: sunk) */
	tb_rect(rp, sel ? shadow : shine, x0, y0, x1, y0 + ly - 1);
	tb_rect(rp, sel ? shadow : shine, x0, y0, x0 + lx - 1, y1);
	tb_rect(rp, sel ? shine : shadow, x0, y1 - ly + 1, x1, y1);
	tb_rect(rp, sel ? shine : shadow, x1 - lx + 1, y0, x1, y1);
	cx = x0 + w / 2; cy = y0 + h / 2;
	if (d->which == 0) {   /* close: a small square, dark frame, light inside */
		s = h * 3 / 10;
		tb_rect(rp, ink, cx - s, cy - s, cx + s - 1, cy + s - 1);
		tb_rect(rp, sel ? bg : shine, cx - s + lx, cy - s + ly, cx + s - 1 - lx, cy + s - 1 - ly);
	} else {               /* depth: a window behind (outline) and one in front (filled) */
		int bw = w * 2 / 5, bh = h * 2 / 5, ox = w / 8, oy = h / 8;
		int ax = cx - bw / 2 - ox / 2 - lx, ay = cy - bh / 2 - oy / 2 - ly;
		tb_rect(rp, ink, ax, ay, ax + bw - 1, ay + bh - 1);
		tb_rect(rp, bg, ax + lx, ay + ly, ax + bw - 1 - lx, ay + bh - 1 - ly);
		ax += ox + lx; ay += oy + ly;
		tb_rect(rp, ink, ax, ay, ax + bw - 1, ay + bh - 1);
		tb_rect(rp, sel ? bg : shine, ax + lx, ay + ly, ax + bw - 1 - lx, ay + bh - 1 - ly);
	}
}

static ULONG tb_dispatch(register struct IClass *cl __asm("a0"), register Object *o __asm("a2"), register Msg msg __asm("a1"))
{
	switch (msg->MethodID) {
	case OM_NEW: {
		Object *n = (Object *)DoSuperMethodA(cl, o, msg);
		if (n) {
			struct TagItem *t = ((struct opSet *)msg)->ops_AttrList;
			struct TBData *d = INST_DATA(cl, n);
			d->which = 0;
			for (; t && t->ti_Tag != TAG_DONE; t++) if (t->ti_Tag == TB_WHICH) d->which = (int)t->ti_Data;
		}
		return (ULONG)n;
	}
	case IM_DRAW: case IM_DRAWFRAME:
		tb_draw(cl, o, (struct impDraw *)msg);
		return 0;
	}
	return DoSuperMethodA(cl, o, msg);
}

static void tb_free_class(void)
{
	if (tbclass && FreeClass(tbclass)) tbclass = NULL;
}

void Big_TitleGadgets(struct Window *win, int close, int depth)
{
	struct TBWin *t = NULL;
	int i, h, w;
	if (!Big_On || !win) return;
	for (i = 0; i < 3; i++) if (!tbwins[i].win) { t = &tbwins[i]; break; }
	if (!t) return;
	if (!tbclass) {
		tbclass = MakeClass(NULL, (ClassID)"imageclass", NULL, sizeof(struct TBData), 0);
		if (!tbclass) return;
		tbclass->cl_Dispatcher.h_Entry = (ULONG (*)())tb_dispatch;
		atexit(tb_free_class);
	}
	h = win->BorderTop;
	w = Big_TitleWidth(h);
	for (i = 0; i < 2; i++) {
		if (i == 0 ? !close : !depth) continue;
		t->img[i] = NewObject(tbclass, NULL, IA_Width, w, IA_Height, h, TB_WHICH, i, TAG_DONE);
		if (!t->img[i]) continue;
		t->gad[i] = NewObject(NULL, (ClassID)"buttongclass",
			i == 0 ? GA_Left : GA_RelRight, i == 0 ? 0 : -(w - 1), GA_Top, 0, GA_Width, w, GA_Height, h,
			GA_Image, (ULONG)t->img[i], GA_TopBorder, TRUE, GA_RelVerify, TRUE,
			GA_SysGType, i == 0 ? GTYP_CLOSE : GTYP_WDEPTH, TAG_DONE);
		if (!t->gad[i]) { DisposeObject(t->img[i]); t->img[i] = NULL; continue; }
		AddGList(win, (struct Gadget *)t->gad[i], 0, 1, NULL);   /* in front of the drag bar */
		RefreshGList((struct Gadget *)t->gad[i], win, NULL, 1);
	}
	t->win = win;
}

/* after CloseWindow (the window is only a key here) */
void Big_TitleFree(struct Window *win)
{
	int i, k;
	for (i = 0; i < 3; i++)
		if (win && tbwins[i].win == win) {
			for (k = 0; k < 2; k++) {
				if (tbwins[i].gad[k]) DisposeObject(tbwins[i].gad[k]);
				if (tbwins[i].img[k]) DisposeObject(tbwins[i].img[k]);
				tbwins[i].gad[k] = tbwins[i].img[k] = NULL;
			}
			tbwins[i].win = NULL;
		}
}

int Big_TitleWidth(int h) { return h + h / 4; }
#endif
