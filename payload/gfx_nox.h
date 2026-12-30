#ifndef _NOX_GFX_H_
#define _NOX_GFX_H_

#include <utils/types.h>

/* Landscape 1280x720 Nox palette (ARGB 0xFFRRGGBB) */
#define NOX_CLR_BG          0xFF1B1B1B
#define NOX_CLR_CARD        0xFF232323
#define NOX_CLR_BORDER      0xFF333333
#define NOX_CLR_TRACK       0xFF2C2C2C
#define NOX_CLR_ACCENT      0xFF1BD7C4
#define NOX_CLR_TEXT        0xFFEAEAEA
#define NOX_CLR_MUTED       0xFF8C8C8C
#define NOX_CLR_WARN        0xFFFFC857
#define NOX_CLR_ERROR       0xFFFF5A5F

/* BDK compatibility definitions (used by bdk/storage/sd.c) */
#define TXT_CLR_BG          NOX_CLR_BG
#define TXT_CLR_DEFAULT     NOX_CLR_TEXT
#define TXT_CLR_WARNING     NOX_CLR_WARN
#define TXT_CLR_ERROR       NOX_CLR_ERROR

#define EPRINTF(text)            gfx_eputs(text)
#define EPRINTFARGS(text, ...)   gfx_printf(text "\n", ##__VA_ARGS__)
#define WPRINTF(text)            gfx_wputs(text)
#define WPRINTFARGS(text, ...)   gfx_printf(text "\n", ##__VA_ARGS__)

typedef struct _gfx_ctxt_t {
	u32 *fb;
	u32 width;
	u32 height;
	u32 stride;
} gfx_ctxt_t;

typedef struct _gfx_con_t {
	gfx_ctxt_t *gfx_ctxt;
	u32 fntsz;
	u32 x;
	u32 y;
	u32 fgcol;
	int fillbg;
	u32 bgcol;
	bool mute;
} gfx_con_t;

extern gfx_ctxt_t gfx_ctxt;
extern gfx_con_t  gfx_con;

void nox_gfx_init(u32 *fb);
void nox_gfx_clear(u32 color);
void nox_gfx_fill_rect(u32 x, u32 y, u32 w, u32 h, u32 color);
void nox_gfx_stroke_rect(u32 x, u32 y, u32 w, u32 h, u32 thickness, u32 color);
void nox_gfx_draw_text(u32 x, u32 y, u32 scale, u32 fg, u32 bg, bool fill_bg, const char *s);
void nox_gfx_draw_text_trunc(u32 x, u32 y, u32 scale, u32 max_chars, u32 fg, u32 bg, const char *s);

/* BDK console hooks (muted during normal operation) */
void gfx_printf(const char *fmt, ...);
void gfx_wputs(const char *s);
void gfx_eputs(const char *s);

#endif
