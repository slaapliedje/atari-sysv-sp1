/*
 * novaShadow.c - which part of the screen changed (Xnova).
 *
 * cfb draws into a copy of the screen in main memory (novaInit.c); the
 * Nova's Mach64 is reached only through two 32 KB pages, so before the
 * server waits for clients again the rows that changed are sent to it
 * (novaFlush).  This file finds those rows: every drawing operation on a
 * window, and the screen's own window painting and copying, adds the
 * box it may have touched to one damage box.  Where the box is not cheap
 * to work out (wide lines) the whole window is taken; the flush compares
 * against what the card already holds, so too large a box costs only
 * the comparison.
 *
 * The GC wrapping follows mi/misprite.c.
 */
#include "X.h"
#include "Xproto.h"
#include "misc.h"
#include "scrnintstr.h"
#include "gcstruct.h"
#include "windowstr.h"
#include "pixmapstr.h"
#include "regionstr.h"
#include "dixfontstr.h"
#include "fontstruct.h"
#include "mi.h"
#include "nova.h"

BoxRec	novaDamage;		/* x2 <= x1: nothing to send */

static int	novaGCIndex;
static int	novaScreenW, novaScreenH;

typedef struct {
    GCFuncs	*wrapFuncs;
    GCOps	*wrapOps;	/* NULL: not drawing on a window */
} novaGCRec, *novaGCPtr;

static Bool	(*novaWrapCreateGC)();
static void	(*novaWrapPaintBackground)(), (*novaWrapPaintBorder)();
static void	(*novaWrapCopyWindow)();

void
novaDamageBox(x1, y1, x2, y2)
    int x1, y1, x2, y2;
{
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > novaScreenW) x2 = novaScreenW;
    if (y2 > novaScreenH) y2 = novaScreenH;
    if (x2 <= x1 || y2 <= y1)
	return;
    if (novaDamage.x2 <= novaDamage.x1) {
	novaDamage.x1 = x1; novaDamage.y1 = y1;
	novaDamage.x2 = x2; novaDamage.y2 = y2;
	return;
    }
    if (x1 < novaDamage.x1) novaDamage.x1 = x1;
    if (y1 < novaDamage.y1) novaDamage.y1 = y1;
    if (x2 > novaDamage.x2) novaDamage.x2 = x2;
    if (y2 > novaDamage.y2) novaDamage.y2 = y2;
}

/* a box in the drawable's coordinates, clipped to the window */
static void
novaDamageDraw(pDraw, x1, y1, x2, y2)
    DrawablePtr pDraw;
    int x1, y1, x2, y2;
{
    int wx = pDraw->x, wy = pDraw->y;

    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > (int)pDraw->width) x2 = pDraw->width;
    if (y2 > (int)pDraw->height) y2 = pDraw->height;
    novaDamageBox(wx + x1, wy + y1, wx + x2, wy + y2);
}

#define novaDamageAll(pDraw) \
    novaDamageDraw(pDraw, 0, 0, (int)(pDraw)->width, (int)(pDraw)->height)

/* the box of n points; mode CoordModePrevious makes them relative */
static void
novaDamagePoints(pDraw, mode, n, ppt, grow)
    DrawablePtr pDraw;
    int mode, n, grow;
    DDXPointPtr ppt;
{
    int x, y, x1, y1, x2, y2;

    if (n <= 0)
	return;
    x = x1 = x2 = ppt->x;
    y = y1 = y2 = ppt->y;
    while (--n > 0) {
	ppt++;
	if (mode == CoordModePrevious) {
	    x += ppt->x; y += ppt->y;
	} else {
	    x = ppt->x; y = ppt->y;
	}
	if (x < x1) x1 = x;
	if (x > x2) x2 = x;
	if (y < y1) y1 = y;
	if (y > y2) y2 = y;
    }
    novaDamageDraw(pDraw, x1 - grow, y1 - grow, x2 + 1 + grow, y2 + 1 + grow);
}

static void
novaDamageRects(pDraw, n, pr, grow)
    DrawablePtr pDraw;
    int n, grow;
    xRectangle *pr;
{
    int x1, y1, x2, y2;

    if (n <= 0)
	return;
    x1 = pr->x; y1 = pr->y;
    x2 = pr->x + (int)pr->width; y2 = pr->y + (int)pr->height;
    while (--n > 0) {
	pr++;
	if (pr->x < x1) x1 = pr->x;
	if (pr->y < y1) y1 = pr->y;
	if (pr->x + (int)pr->width > x2) x2 = pr->x + (int)pr->width;
	if (pr->y + (int)pr->height > y2) y2 = pr->y + (int)pr->height;
    }
    novaDamageDraw(pDraw, x1 - grow, y1 - grow, x2 + 1 + grow, y2 + 1 + grow);
}

/* lines: a thin line stays in its points' box; a wide one (joins, caps)
 * is taken as the whole window */
static int
novaLineGrow(pGC)
    GCPtr pGC;
{
    return pGC->lineWidth <= 1 ? 1 : -1;
}

/* text at x, y, count characters at most the font's widest */
static void
novaDamageText(pDraw, pGC, x, y, width, image)
    DrawablePtr pDraw;
    GCPtr pGC;
    int x, y, width, image;
{
    FontPtr f = pGC->font;
    int asc = FONTMAXBOUNDS(f, ascent), desc = FONTMAXBOUNDS(f, descent);
    int lb = FONTMINBOUNDS(f, leftSideBearing), rb = FONTMAXBOUNDS(f, rightSideBearing);

    if (image) {
	if (FONTASCENT(f) > asc) asc = FONTASCENT(f);
	if (FONTDESCENT(f) > desc) desc = FONTDESCENT(f);
    }
    if (lb > 0) lb = 0;
    if (width < 0) {
	x += width;
	width = -width;
    }
    novaDamageDraw(pDraw, x + lb - 1, y - asc - 1,
		   x + width + (rb > 0 ? rb : 0) + 1, y + desc + 1);
}

static int
novaTextWidth(pGC, count)
    GCPtr pGC;
    int count;
{
    return count * FONTMAXBOUNDS(pGC->font, characterWidth);
}

static int
novaGlyphWidth(n, ppci)
    unsigned int n;
    CharInfoPtr *ppci;
{
    int w = 0;

    while (n-- > 0)
	w += (*ppci++)->metrics.characterWidth;
    return w;
}

/*
 * The GC wrappers.
 */
static void novaValidateGC(), novaChangeGC(), novaCopyGC(), novaDestroyGC();
static void novaChangeClip(), novaDestroyClip(), novaCopyClip();

static GCFuncs novaGCFuncs = {
    novaValidateGC, novaChangeGC, novaCopyGC, novaDestroyGC,
    novaChangeClip, novaDestroyClip, novaCopyClip,
};

static void	    novaFillSpans(), novaSetSpans(), novaPutImage();
static RegionPtr    novaCopyArea(), novaCopyPlane();
static void	    novaPolyPoint(), novaPolylines(), novaPolySegment();
static void	    novaPolyRectangle(), novaPolyArc(), novaFillPolygon();
static void	    novaPolyFillRect(), novaPolyFillArc();
static int	    novaPolyText8(), novaPolyText16();
static void	    novaImageText8(), novaImageText16();
static void	    novaImageGlyphBlt(), novaPolyGlyphBlt(), novaPushPixels();
#ifdef NEED_LINEHELPER
static void	    novaLineHelper();
#endif

static GCOps novaGCOps = {
    novaFillSpans, novaSetSpans, novaPutImage, novaCopyArea, novaCopyPlane,
    novaPolyPoint, novaPolylines, novaPolySegment, novaPolyRectangle,
    novaPolyArc, novaFillPolygon, novaPolyFillRect, novaPolyFillArc,
    novaPolyText8, novaPolyText16, novaImageText8, novaImageText16,
    novaImageGlyphBlt, novaPolyGlyphBlt, novaPushPixels
#ifdef NEED_LINEHELPER
    , novaLineHelper
#endif
};

#define GC_PRIV(pGC)	((novaGCPtr)(pGC)->devPrivates[novaGCIndex].ptr)

#define FUNC_PROLOGUE(pGC) \
    novaGCPtr pPriv = GC_PRIV(pGC); \
    (pGC)->funcs = pPriv->wrapFuncs; \
    if (pPriv->wrapOps) \
	(pGC)->ops = pPriv->wrapOps;

#define FUNC_EPILOGUE(pGC) \
    pPriv->wrapFuncs = (pGC)->funcs; \
    (pGC)->funcs = &novaGCFuncs; \
    if (pPriv->wrapOps) { \
	pPriv->wrapOps = (pGC)->ops; \
	(pGC)->ops = &novaGCOps; \
    }

#define OP_PROLOGUE(pGC) \
    novaGCPtr pPriv = GC_PRIV(pGC); \
    GCFuncs *oldFuncs = (pGC)->funcs; \
    (pGC)->funcs = pPriv->wrapFuncs; \
    (pGC)->ops = pPriv->wrapOps;

#define OP_EPILOGUE(pGC) \
    pPriv->wrapOps = (pGC)->ops; \
    (pGC)->funcs = oldFuncs; \
    (pGC)->ops = &novaGCOps;

static void
novaValidateGC(pGC, changes, pDraw)
    GCPtr pGC;
    unsigned long changes;
    DrawablePtr pDraw;
{
    FUNC_PROLOGUE(pGC);
    (*pGC->funcs->ValidateGC)(pGC, changes, pDraw);
    /* only drawing on windows reaches the screen */
    pPriv->wrapOps = (pDraw->type == DRAWABLE_WINDOW) ? pGC->ops : NULL;
    FUNC_EPILOGUE(pGC);
}

static void
novaChangeGC(pGC, mask)
    GCPtr pGC;
    unsigned long mask;
{
    FUNC_PROLOGUE(pGC);
    (*pGC->funcs->ChangeGC)(pGC, mask);
    FUNC_EPILOGUE(pGC);
}

static void
novaCopyGC(pGCSrc, mask, pGCDst)
    GCPtr pGCSrc, pGCDst;
    unsigned long mask;
{
    FUNC_PROLOGUE(pGCDst);
    (*pGCDst->funcs->CopyGC)(pGCSrc, mask, pGCDst);
    FUNC_EPILOGUE(pGCDst);
}

static void
novaDestroyGC(pGC)
    GCPtr pGC;
{
    FUNC_PROLOGUE(pGC);
    (*pGC->funcs->DestroyGC)(pGC);
    FUNC_EPILOGUE(pGC);
}

static void
novaChangeClip(pGC, type, pvalue, nrects)
    GCPtr pGC;
    int type, nrects;
    pointer pvalue;
{
    FUNC_PROLOGUE(pGC);
    (*pGC->funcs->ChangeClip)(pGC, type, pvalue, nrects);
    FUNC_EPILOGUE(pGC);
}

static void
novaCopyClip(pgcDst, pgcSrc)
    GCPtr pgcDst, pgcSrc;
{
    FUNC_PROLOGUE(pgcDst);
    (*pgcDst->funcs->CopyClip)(pgcDst, pgcSrc);
    FUNC_EPILOGUE(pgcDst);
}

static void
novaDestroyClip(pGC)
    GCPtr pGC;
{
    FUNC_PROLOGUE(pGC);
    (*pGC->funcs->DestroyClip)(pGC);
    FUNC_EPILOGUE(pGC);
}

static void
novaFillSpans(pDraw, pGC, n, ppt, pwidth, fSorted)
    DrawablePtr pDraw;
    GCPtr pGC;
    int n, *pwidth, fSorted;
    DDXPointPtr ppt;
{
    int i, x1, x2, y1, y2;

    OP_PROLOGUE(pGC);
    if (n > 0) {
	x1 = ppt[0].x; x2 = ppt[0].x + pwidth[0];
	y1 = y2 = ppt[0].y;
	for (i = 1; i < n; i++) {
	    if (ppt[i].x < x1) x1 = ppt[i].x;
	    if (ppt[i].x + pwidth[i] > x2) x2 = ppt[i].x + pwidth[i];
	    if (ppt[i].y < y1) y1 = ppt[i].y;
	    if (ppt[i].y > y2) y2 = ppt[i].y;
	}
	novaDamageDraw(pDraw, x1, y1, x2, y2 + 1);
    }
    (*pGC->ops->FillSpans)(pDraw, pGC, n, ppt, pwidth, fSorted);
    OP_EPILOGUE(pGC);
}

static void
novaSetSpans(pDraw, pGC, psrc, ppt, pwidth, n, fSorted)
    DrawablePtr pDraw;
    GCPtr pGC;
    char *psrc;
    DDXPointPtr ppt;
    int *pwidth, n, fSorted;
{
    int i, x1, x2, y1, y2;

    OP_PROLOGUE(pGC);
    if (n > 0) {
	x1 = ppt[0].x; x2 = ppt[0].x + pwidth[0];
	y1 = y2 = ppt[0].y;
	for (i = 1; i < n; i++) {
	    if (ppt[i].x < x1) x1 = ppt[i].x;
	    if (ppt[i].x + pwidth[i] > x2) x2 = ppt[i].x + pwidth[i];
	    if (ppt[i].y < y1) y1 = ppt[i].y;
	    if (ppt[i].y > y2) y2 = ppt[i].y;
	}
	novaDamageDraw(pDraw, x1, y1, x2, y2 + 1);
    }
    (*pGC->ops->SetSpans)(pDraw, pGC, psrc, ppt, pwidth, n, fSorted);
    OP_EPILOGUE(pGC);
}

static void
novaPutImage(pDraw, pGC, depth, x, y, w, h, leftPad, format, pImage)
    DrawablePtr pDraw;
    GCPtr pGC;
    int depth, x, y, w, h, leftPad, format;
    char *pImage;
{
    OP_PROLOGUE(pGC);
    novaDamageDraw(pDraw, x, y, x + w, y + h);
    (*pGC->ops->PutImage)(pDraw, pGC, depth, x, y, w, h, leftPad, format, pImage);
    OP_EPILOGUE(pGC);
}

static RegionPtr
novaCopyArea(pSrc, pDst, pGC, srcx, srcy, w, h, dstx, dsty)
    DrawablePtr pSrc, pDst;
    GCPtr pGC;
    int srcx, srcy, w, h, dstx, dsty;
{
    RegionPtr r;

    OP_PROLOGUE(pGC);
    novaDamageDraw(pDst, dstx, dsty, dstx + w, dsty + h);
    r = (*pGC->ops->CopyArea)(pSrc, pDst, pGC, srcx, srcy, w, h, dstx, dsty);
    OP_EPILOGUE(pGC);
    return r;
}

static RegionPtr
novaCopyPlane(pSrc, pDst, pGC, srcx, srcy, w, h, dstx, dsty, plane)
    DrawablePtr pSrc, pDst;
    GCPtr pGC;
    int srcx, srcy, w, h, dstx, dsty;
    unsigned long plane;
{
    RegionPtr r;

    OP_PROLOGUE(pGC);
    novaDamageDraw(pDst, dstx, dsty, dstx + w, dsty + h);
    r = (*pGC->ops->CopyPlane)(pSrc, pDst, pGC, srcx, srcy, w, h, dstx, dsty, plane);
    OP_EPILOGUE(pGC);
    return r;
}

static void
novaPolyPoint(pDraw, pGC, mode, npt, ppt)
    DrawablePtr pDraw;
    GCPtr pGC;
    int mode, npt;
    xPoint *ppt;
{
    OP_PROLOGUE(pGC);
    novaDamagePoints(pDraw, mode, npt, (DDXPointPtr)ppt, 0);
    (*pGC->ops->PolyPoint)(pDraw, pGC, mode, npt, ppt);
    OP_EPILOGUE(pGC);
}

static void
novaPolylines(pDraw, pGC, mode, npt, ppt)
    DrawablePtr pDraw;
    GCPtr pGC;
    int mode, npt;
    DDXPointPtr ppt;
{
    int g;

    OP_PROLOGUE(pGC);
    if ((g = novaLineGrow(pGC)) < 0)
	novaDamageAll(pDraw);
    else
	novaDamagePoints(pDraw, mode, npt, ppt, g);
    (*pGC->ops->Polylines)(pDraw, pGC, mode, npt, ppt);
    OP_EPILOGUE(pGC);
}

static void
novaPolySegment(pDraw, pGC, nseg, pSegs)
    DrawablePtr pDraw;
    GCPtr pGC;
    int nseg;
    xSegment *pSegs;
{
    int i, x1, y1, x2, y2, g;

    OP_PROLOGUE(pGC);
    if ((g = novaLineGrow(pGC)) < 0)
	novaDamageAll(pDraw);
    else if (nseg > 0) {
	x1 = x2 = pSegs[0].x1; y1 = y2 = pSegs[0].y1;
	for (i = 0; i < nseg; i++) {
#define SEGPT(px, py) \
	    if (px < x1) x1 = px; if (px > x2) x2 = px; \
	    if (py < y1) y1 = py; if (py > y2) y2 = py;
	    SEGPT(pSegs[i].x1, pSegs[i].y1)
	    SEGPT(pSegs[i].x2, pSegs[i].y2)
	}
	novaDamageDraw(pDraw, x1 - g, y1 - g, x2 + 1 + g, y2 + 1 + g);
    }
    (*pGC->ops->PolySegment)(pDraw, pGC, nseg, pSegs);
    OP_EPILOGUE(pGC);
}

static void
novaPolyRectangle(pDraw, pGC, nrects, pRects)
    DrawablePtr pDraw;
    GCPtr pGC;
    int nrects;
    xRectangle *pRects;
{
    int g;

    OP_PROLOGUE(pGC);
    if ((g = novaLineGrow(pGC)) < 0)
	novaDamageAll(pDraw);
    else
	novaDamageRects(pDraw, nrects, pRects, g);
    (*pGC->ops->PolyRectangle)(pDraw, pGC, nrects, pRects);
    OP_EPILOGUE(pGC);
}

static void
novaPolyArc(pDraw, pGC, narcs, parcs)
    DrawablePtr pDraw;
    GCPtr pGC;
    int narcs;
    xArc *parcs;
{
    int g;

    OP_PROLOGUE(pGC);
    if ((g = novaLineGrow(pGC)) < 0)
	novaDamageAll(pDraw);
    else
	novaDamageRects(pDraw, narcs, (xRectangle *)parcs, g);	/* x, y, w, h first */
    (*pGC->ops->PolyArc)(pDraw, pGC, narcs, parcs);
    OP_EPILOGUE(pGC);
}

static void
novaFillPolygon(pDraw, pGC, shape, mode, count, pPts)
    DrawablePtr pDraw;
    GCPtr pGC;
    int shape, mode, count;
    DDXPointPtr pPts;
{
    OP_PROLOGUE(pGC);
    novaDamagePoints(pDraw, mode, count, pPts, 1);
    (*pGC->ops->FillPolygon)(pDraw, pGC, shape, mode, count, pPts);
    OP_EPILOGUE(pGC);
}

static void
novaPolyFillRect(pDraw, pGC, nrects, prects)
    DrawablePtr pDraw;
    GCPtr pGC;
    int nrects;
    xRectangle *prects;
{
    OP_PROLOGUE(pGC);
    novaDamageRects(pDraw, nrects, prects, 0);
    (*pGC->ops->PolyFillRect)(pDraw, pGC, nrects, prects);
    OP_EPILOGUE(pGC);
}

static void
novaPolyFillArc(pDraw, pGC, narcs, parcs)
    DrawablePtr pDraw;
    GCPtr pGC;
    int narcs;
    xArc *parcs;
{
    OP_PROLOGUE(pGC);
    novaDamageRects(pDraw, narcs, (xRectangle *)parcs, 1);
    (*pGC->ops->PolyFillArc)(pDraw, pGC, narcs, parcs);
    OP_EPILOGUE(pGC);
}

static int
novaPolyText8(pDraw, pGC, x, y, count, chars)
    DrawablePtr pDraw;
    GCPtr pGC;
    int x, y, count;
    char *chars;
{
    int r;

    OP_PROLOGUE(pGC);
    novaDamageText(pDraw, pGC, x, y, novaTextWidth(pGC, count), 0);
    r = (*pGC->ops->PolyText8)(pDraw, pGC, x, y, count, chars);
    OP_EPILOGUE(pGC);
    return r;
}

static int
novaPolyText16(pDraw, pGC, x, y, count, chars)
    DrawablePtr pDraw;
    GCPtr pGC;
    int x, y, count;
    unsigned short *chars;
{
    int r;

    OP_PROLOGUE(pGC);
    novaDamageText(pDraw, pGC, x, y, novaTextWidth(pGC, count), 0);
    r = (*pGC->ops->PolyText16)(pDraw, pGC, x, y, count, chars);
    OP_EPILOGUE(pGC);
    return r;
}

static void
novaImageText8(pDraw, pGC, x, y, count, chars)
    DrawablePtr pDraw;
    GCPtr pGC;
    int x, y, count;
    char *chars;
{
    OP_PROLOGUE(pGC);
    novaDamageText(pDraw, pGC, x, y, novaTextWidth(pGC, count), 1);
    (*pGC->ops->ImageText8)(pDraw, pGC, x, y, count, chars);
    OP_EPILOGUE(pGC);
}

static void
novaImageText16(pDraw, pGC, x, y, count, chars)
    DrawablePtr pDraw;
    GCPtr pGC;
    int x, y, count;
    unsigned short *chars;
{
    OP_PROLOGUE(pGC);
    novaDamageText(pDraw, pGC, x, y, novaTextWidth(pGC, count), 1);
    (*pGC->ops->ImageText16)(pDraw, pGC, x, y, count, chars);
    OP_EPILOGUE(pGC);
}

static void
novaImageGlyphBlt(pDraw, pGC, x, y, nglyph, ppci, pglyphBase)
    DrawablePtr pDraw;
    GCPtr pGC;
    int x, y;
    unsigned int nglyph;
    CharInfoPtr *ppci;
    pointer pglyphBase;
{
    OP_PROLOGUE(pGC);
    novaDamageText(pDraw, pGC, x, y, novaGlyphWidth(nglyph, ppci), 1);
    (*pGC->ops->ImageGlyphBlt)(pDraw, pGC, x, y, nglyph, ppci, pglyphBase);
    OP_EPILOGUE(pGC);
}

static void
novaPolyGlyphBlt(pDraw, pGC, x, y, nglyph, ppci, pglyphBase)
    DrawablePtr pDraw;
    GCPtr pGC;
    int x, y;
    unsigned int nglyph;
    CharInfoPtr *ppci;
    pointer pglyphBase;
{
    OP_PROLOGUE(pGC);
    novaDamageText(pDraw, pGC, x, y, novaGlyphWidth(nglyph, ppci), 0);
    (*pGC->ops->PolyGlyphBlt)(pDraw, pGC, x, y, nglyph, ppci, pglyphBase);
    OP_EPILOGUE(pGC);
}

static void
novaPushPixels(pGC, pBitMap, pDraw, w, h, x, y)
    GCPtr pGC;
    PixmapPtr pBitMap;
    DrawablePtr pDraw;
    int w, h, x, y;
{
    OP_PROLOGUE(pGC);
    novaDamageDraw(pDraw, x, y, x + w, y + h);
    (*pGC->ops->PushPixels)(pGC, pBitMap, pDraw, w, h, x, y);
    OP_EPILOGUE(pGC);
}

#ifdef NEED_LINEHELPER
static void
novaLineHelper()
{
    FatalError("novaLineHelper called\n");
}
#endif

/*
 * The screen's own painting.
 */
static Bool
novaCreateGC(pGC)
    GCPtr pGC;
{
    ScreenPtr pScreen = pGC->pScreen;
    novaGCPtr pPriv = GC_PRIV(pGC);
    Bool ret;

    pScreen->CreateGC = novaWrapCreateGC;
    ret = (*pScreen->CreateGC)(pGC);
    pPriv->wrapOps = NULL;
    pPriv->wrapFuncs = pGC->funcs;
    pGC->funcs = &novaGCFuncs;
    pScreen->CreateGC = novaCreateGC;
    return ret;
}

static void
novaPaintWindowBackground(pWin, pRegion, what)
    WindowPtr pWin;
    RegionPtr pRegion;
    int what;
{
    ScreenPtr pScreen = pWin->drawable.pScreen;
    BoxPtr b = REGION_EXTENTS(pScreen, pRegion);

    novaDamageBox(b->x1, b->y1, b->x2, b->y2);
    pScreen->PaintWindowBackground = novaWrapPaintBackground;
    (*pScreen->PaintWindowBackground)(pWin, pRegion, what);
    pScreen->PaintWindowBackground = novaPaintWindowBackground;
}

static void
novaPaintWindowBorder(pWin, pRegion, what)
    WindowPtr pWin;
    RegionPtr pRegion;
    int what;
{
    ScreenPtr pScreen = pWin->drawable.pScreen;
    BoxPtr b = REGION_EXTENTS(pScreen, pRegion);

    novaDamageBox(b->x1, b->y1, b->x2, b->y2);
    pScreen->PaintWindowBorder = novaWrapPaintBorder;
    (*pScreen->PaintWindowBorder)(pWin, pRegion, what);
    pScreen->PaintWindowBorder = novaPaintWindowBorder;
}

static void
novaCopyWindow(pWin, ptOldOrg, prgnSrc)
    WindowPtr pWin;
    DDXPointRec ptOldOrg;
    RegionPtr prgnSrc;
{
    ScreenPtr pScreen = pWin->drawable.pScreen;
    BoxPtr b;

    pScreen->CopyWindow = novaWrapCopyWindow;
    (*pScreen->CopyWindow)(pWin, ptOldOrg, prgnSrc);
    pScreen->CopyWindow = novaCopyWindow;
    b = REGION_EXTENTS(pScreen, &pWin->borderClip);	/* where it went */
    novaDamageBox(b->x1, b->y1, b->x2, b->y2);
}

/* After cfbScreenInit, before miDCInitialize (the cursor's drawing must
 * come through here too). */
Bool
novaShadowInit(pScreen, width, height)
    ScreenPtr pScreen;
    int width, height;
{
    novaScreenW = width;
    novaScreenH = height;
    novaDamage.x1 = novaDamage.x2 = 0;
    novaGCIndex = AllocateGCPrivateIndex();
    if (novaGCIndex < 0 ||
	!AllocateGCPrivate(pScreen, novaGCIndex, sizeof(novaGCRec)))
	return FALSE;
    novaWrapCreateGC = pScreen->CreateGC;
    pScreen->CreateGC = novaCreateGC;
    novaWrapPaintBackground = pScreen->PaintWindowBackground;
    pScreen->PaintWindowBackground = novaPaintWindowBackground;
    novaWrapPaintBorder = pScreen->PaintWindowBorder;
    pScreen->PaintWindowBorder = novaPaintWindowBorder;
    novaWrapCopyWindow = pScreen->CopyWindow;
    pScreen->CopyWindow = novaCopyWindow;
    novaDamageBox(0, 0, width, height);		/* the first picture, whole */
    return TRUE;
}
