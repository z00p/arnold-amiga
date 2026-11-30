/* rtg_mode.c - the user's choice of RTG mode (MIT, see ../LICENSE).
 *
 * From AmiPCEngine 2.1 (13 Nov 2026), where the same code is in 68k asm
 * (asm/rtgmode.s here). The emulator keeps one ModeID in its prefs, 0 meaning
 * "automatic" (rtg_open's own choice). The user sets it with a word,
 *   RTGMODE=AUTO | RTGMODE=800x600 | RTGMODE=$50041100 (or 0x50041100)
 * as a ToolType or on the Shell, or with an ASL screen mode requester from the
 * emulator's menu. The menu shows rtg_x_mode_label(): "RTG 960x540".
 * rtg_x_mode_resolve() applies the order: word, then saved prefs, then
 * automatic; a mode that is gone (another monitor file, another board) is
 * dropped quietly. rtg_open() itself falls back to its own choice when the
 * mode can't be opened.
 *
 * Only rtg_x_mode_parse() is portable (the host test builds it alone).
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "rtgfw.h"

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int hexval(int c)
{
	c = lower(c);
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}

/* AUTO, <w>x<h> (decimal, x or X) or a ModeID in hex after $ or 0x. Leading and trailing blanks and
 * quotes are skipped. A ModeID of 0 is not one (0 means automatic in the prefs). */
int rtg_x_mode_parse(const char *s, uint32_t *id, uint16_t *w, uint16_t *h)
{
	const char *e;
	if (!s) return RTG_MODE_BAD;
	while (*s == ' ' || *s == '\t' || *s == '"') s++;
	e = s + strlen(s);
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '"' || e[-1] == '\n' || e[-1] == '\r')) e--;
	if (e - s == 4 && lower(s[0]) == 'a' && lower(s[1]) == 'u' && lower(s[2]) == 't' && lower(s[3]) == 'o')
		return RTG_MODE_AUTO;
	if (s < e && (*s == '$' || (e - s > 2 && s[0] == '0' && lower(s[1]) == 'x'))) {
		uint32_t v = 0;
		int n = 0;
		s += *s == '$' ? 1 : 2;
		for (; s < e; s++, n++) {
			int d = hexval(*s);
			if (d < 0 || n >= 8) return RTG_MODE_BAD;
			v = v << 4 | (uint32_t)d;
		}
		if (!n || !v) return RTG_MODE_BAD;
		if (id) *id = v;
		return RTG_MODE_ID;
	}
	{
		uint32_t a = 0, b = 0;
		int na = 0, nb = 0;
		for (; s < e && *s >= '0' && *s <= '9' && na < 5; s++, na++) a = a * 10 + (uint32_t)(*s - '0');
		if (!na || s >= e || lower(*s) != 'x') return RTG_MODE_BAD;
		for (s++; s < e && *s >= '0' && *s <= '9' && nb < 5; s++, nb++) b = b * 10 + (uint32_t)(*s - '0');
		if (!nb || s != e || !a || !b || a > 65535 || b > 65535) return RTG_MODE_BAD;
		if (w) *w = (uint16_t)a;
		if (h) *h = (uint16_t)b;
		return RTG_MODE_SIZE;
	}
}

#if defined(__amigaos__)

#include <exec/types.h>
#include <utility/hooks.h>
#include <libraries/asl.h>
#include <intuition/intuition.h>
#define ASL_BASE_NAME rtg_AslBase
#include <proto/exec.h>
#include <proto/asl.h>

static struct Library *rtg_AslBase;   /* opened only while the requester is up */

static int depth_group(int f)
{
	if (f == RTG_FMT_CLUT8) return 8;
	if (f == RTG_FMT_RGB565 || f == RTG_FMT_RGB565PC) return 16;
	if (f >= RTG_FMT_ARGB32 && f <= RTG_FMT_RGBA32) return 32;
	return 0;
}

int rtg_x_mode_ok(uint32_t id, int depth, int min_w, int min_h, int max_w, int max_h)
{
	RtgModeInfo m;
	int g;
	if (!id || !rtg_x_mode_info(id, &m)) return 0;
	g = depth_group(m.fmt);
	if (!g || (depth && g != depth)) return 0;
	if (m.w < min_w || m.h < min_h) return 0;
	if ((max_w && m.w > max_w) || (max_h && m.h > max_h)) return 0;
	return 1;
}

uint32_t rtg_x_mode_find(int w, int h, int depth)
{
	enum { MAXMODES = 2048 };          /* VideoCore lists about 580 modes, small ones first: read them all */
	RtgModeInfo *m = (RtgModeInfo *)AllocVec(MAXMODES * sizeof(RtgModeInfo), MEMF_ANY);
	uint32_t id = 0;
	int n, i;
	if (!m) return 0;
	rtg_x_hold(1);
	n = rtg_x_modes(m, MAXMODES);
	rtg_x_hold(0);
	for (i = 0; i < n && !id; i++) {
		int g = depth_group(m[i].fmt);
		if (g && (!depth || g == depth) && m[i].w == w && m[i].h == h) id = m[i].id;
	}
	FreeVec(m);
	return id;
}

void rtg_x_mode_label(uint32_t id, char *buf, int len)
{
	RtgModeInfo m;
	if (!buf || len < 1) return;
	if (!id) snprintf(buf, (size_t)len, "Automatic");
	else if (rtg_x_mode_info(id, &m)) snprintf(buf, (size_t)len, "RTG %dx%d", (int)m.w, (int)m.h);
	else snprintf(buf, (size_t)len, "RTG $%08lX", (unsigned long)id);
}

uint32_t rtg_x_mode_resolve(const char *arg, uint32_t saved, int depth, int min_w, int min_h, int max_w, int max_h,
                            int *from)
{
	uint32_t id = 0;
	uint16_t w = 0, h = 0;
	int k = arg ? rtg_x_mode_parse(arg, &id, &w, &h) : RTG_MODE_BAD, ok;
	if (from) *from = 0;
	if (k == RTG_MODE_AUTO) { if (from) *from = 1; return 0; }
	if (k == RTG_MODE_SIZE) id = rtg_x_mode_find(w, h, depth);
	rtg_x_hold(1);
	if ((k == RTG_MODE_SIZE || k == RTG_MODE_ID) && rtg_x_mode_ok(id, depth, min_w, min_h, max_w, max_h)) {
		rtg_x_hold(0);
		if (from) *from = 1;
		return id;
	}
	ok = rtg_x_mode_ok(saved, depth, min_w, min_h, max_w, max_h);
	rtg_x_hold(0);
	if (ok) { if (from) *from = 2; return saved; }
	return 0;
}

/* the requester's filter: ASL calls it with the hook in a0, the requester in a2 and the ModeID in a1 */
struct pick_limits { int depth, min_w, min_h, max_w, max_h; };

static ULONG pick_filter(register struct Hook *hk __asm("a0"), register APTR req __asm("a2"),
                         register ULONG id __asm("a1"))
{
	const struct pick_limits *l = (const struct pick_limits *)hk->h_Data;
	(void)req;
	return (ULONG)rtg_x_mode_ok(id, l->depth, l->min_w, l->min_h, l->max_w, l->max_h);
}

uint32_t rtg_x_mode_pick(struct Window *win, struct Screen *scr, uint32_t initial, int depth,
                         int min_w, int min_h, int max_w, int max_h, const char *title)
{
	struct pick_limits l;
	struct Hook hk;
	struct ScreenModeRequester *sm;
	uint32_t id = 0;
	struct TagItem tags[8];
	int t = 0;
	rtg_AslBase = OpenLibrary((CONST_STRPTR)"asl.library", 38);
	if (!rtg_AslBase) return 0;
	l.depth = depth; l.min_w = min_w; l.min_h = min_h; l.max_w = max_w; l.max_h = max_h;
	memset(&hk, 0, sizeof hk);
	hk.h_Entry = (void *)pick_filter;
	hk.h_Data = &l;
	rtg_x_hold(1);
	if (win) {
		tags[t].ti_Tag = ASLSM_Window; tags[t++].ti_Data = (ULONG)win;
		tags[t].ti_Tag = ASLSM_SleepWindow; tags[t++].ti_Data = TRUE;
	} else if (scr) {
		tags[t].ti_Tag = ASLSM_Screen; tags[t++].ti_Data = (ULONG)scr;
	}
	tags[t].ti_Tag = ASLSM_TitleText; tags[t++].ti_Data = (ULONG)(title ? title : "RTG screen mode");
	if (initial) { tags[t].ti_Tag = ASLSM_InitialDisplayID; tags[t++].ti_Data = initial; }
	tags[t].ti_Tag = ASLSM_FilterFunc; tags[t++].ti_Data = (ULONG)&hk;
	tags[t].ti_Tag = TAG_DONE; tags[t].ti_Data = 0;
	sm = (struct ScreenModeRequester *)AllocAslRequest(ASL_ScreenModeRequest, tags);
	if (sm) {
		if (AslRequest(sm, NULL) && rtg_x_mode_ok(sm->sm_DisplayID, depth, min_w, min_h, max_w, max_h))
			id = sm->sm_DisplayID;
		FreeAslRequest(sm);
	}
	rtg_x_hold(0);
	CloseLibrary(rtg_AslBase);
	rtg_AslBase = NULL;
	return id;
}

#endif
