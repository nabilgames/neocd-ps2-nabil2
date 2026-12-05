#include <tamtypes.h>
#include <kernel.h>
#include <malloc.h>
#include <string.h>
#include <gs_privileged.h>
#include "gsDefs.h"
#include "gsDriver.h"
#include "gsPipe.h"

/* Registres DMA Canal 2 (GIF) */
#define D2_CHCR  (*(volatile u32 *)0x1000A000)
#define D2_MADR  (*(volatile u32 *)0x1000A010)
#define D2_QWC   (*(volatile u32 *)0x1000A020)
#define D2_TADR  (*(volatile u32 *)0x1000A030)

#define DMA_TAG_CNT(qwc) ((u64)(qwc) | (1ULL << 28))
#define DMA_TAG_REF(qwc, addr) ((u64)(qwc) | (3ULL << 28) | ((u64)(u32)(addr) << 32))
#define DMA_TAG_END(qwc) ((u64)(qwc) | (7ULL << 28))

static u64 *gs_pipe_buf = NULL;
static u64 *gs_pipe_ptr = NULL;
static u32 gs_pipe_size = 0x40000;

static u32 disp_width = 320;
static u32 disp_height = 224;
static u32 disp_xpos = 0;
static u32 disp_ypos = 0;
static u32 disp_psm = GS_PSMCT32;
static u32 disp_num_bufs = 2;
static u32 fb_base[3] = {0, 0, 0};
static u32 zbuf_base = 0;
static u32 tex_base = 0;
static u32 cur_disp_buf = 0;
static u32 cur_draw_buf = 1;
static volatile int buf_ready[3] = {0, 0, 0};

static u32 current_ztest = 0;
static u32 current_alpha = 0;
static u32 current_filter = GS_FILTER_NEAREST;
static int origin_x = 0;
static int origin_y = 0;

static void dma_wait(void)
{
	while (D2_CHCR & 0x100);
}

static void dma_send_chain(void *addr)
{
	dma_wait();
	FlushCache(0);
	D2_TADR = (u32)addr & 0x0FFFFFFF;
	D2_QWC = 0;
	D2_CHCR = 0x105;
	dma_wait();
}

static void pipe_push_ad(u8 reg, u64 val)
{
	if (!gs_pipe_buf) gsPipeInit(0x40000);
	if ((u32)((u8 *)gs_pipe_ptr - (u8 *)gs_pipe_buf) >= (gs_pipe_size - 256)) {
		pipeFlush();
	}
	*gs_pipe_ptr++ = val;
	*gs_pipe_ptr++ = reg;
}

void gsPipeInit(unsigned int size)
{
	if (size > 0) gs_pipe_size = size;
	if (!gs_pipe_buf) {
		gs_pipe_buf = (u64 *)memalign(64, gs_pipe_size);
	}
	gs_pipe_ptr = gs_pipe_buf + 4;
}

void pipeInit(unsigned long *dmatadr)
{
	(void)dmatadr;
	gsPipeInit(gs_pipe_size);
}

unsigned int pipeGetPipeSize(void)
{
	return gs_pipe_size;
}

void pipeFlush(void)
{
	u32 qwc;
	if (!gs_pipe_buf || gs_pipe_ptr <= gs_pipe_buf + 4) return;
	qwc = (u32)(gs_pipe_ptr - (gs_pipe_buf + 4)) / 2;
	gs_pipe_buf[0] = DMA_TAG_END(qwc + 1);
	gs_pipe_buf[1] = 0;
	gs_pipe_buf[2] = GIF_SET_TAG(qwc, 1, 0, 0, 0, 1);
	gs_pipe_buf[3] = 0x0E;
	dma_send_chain(gs_pipe_buf);
	gs_pipe_ptr = gs_pipe_buf + 4;
}

void pipeFlushCheck(void)
{
	if (gs_pipe_buf && (u32)((u8 *)gs_pipe_ptr - (u8 *)gs_pipe_buf) >= (gs_pipe_size / 2)) {
		pipeFlush();
	}
}

void pipeFlushInt(void)
{
	pipeFlush();
}

void pipeReInit(void)
{
	pipeSetZTestEnable(current_ztest);
	pipeSetAlphaEnable(current_alpha);
	pipe_push_ad(GS_REG_PRMODECONT, 1);
	pipe_push_ad(GS_REG_COLCLAMP, 1);
	pipe_push_ad(GS_REG_DTHE, 0);
}

void gsInit(void)
{
	GS_CSR = 0x200;
	asm("sync.p");
	asm("nop");
	GS_CSR = 0;
	gsPipeInit(0x40000);
}

void gsSetDisplayMode(unsigned int width, unsigned int height,
		      unsigned int xpos, unsigned int ypos,
		      unsigned int psm, unsigned int num_bufs,
		      unsigned int TVmode, unsigned int TVinterlace,
		      unsigned int zbuffer, unsigned int zpsm)
{
	u32 fbw = (width + 63) & ~63;
	u32 bpp = gsGetBytesPerPixel(psm);
	/* Alignement sur page VRAM de 8192 octets */
	u32 fb_bytes = (fbw * height * bpp + 8191) & ~8191;
	u32 i;

	disp_width = width;
	disp_height = height;
	disp_xpos = xpos;
	disp_ypos = ypos;
	disp_psm = psm;
	/* Toujours 2 buffers pour garder suffisamment de VRAM pour les textures */
	disp_num_bufs = (num_bufs >= 2) ? 2 : 1;

	if (TVmode == GS_TV_AUTO) {
		TVmode = ((*((char *)0x1FC7FF52)) == 'E') ? GS_TV_PAL : GS_TV_NTSC;
	}
	SetGsCrt(TVinterlace, TVmode, 1);

	for (i = 0; i < disp_num_bufs; i++) {
		fb_base[i] = i * fb_bytes;
		buf_ready[i] = 0;
	}
	zbuf_base = disp_num_bufs * fb_bytes;
	if (zbuffer) {
		tex_base = zbuf_base + ((fbw * height * gsGetBytesPerPixel(zpsm) + 8191) & ~8191);
	} else {
		tex_base = zbuf_base;
	}

	cur_disp_buf = 0;
	cur_draw_buf = (disp_num_bufs > 1) ? 1 : 0;

	GS_PMODE = 0x0065;
	GS_SMODE2 = TVinterlace ? 1 : 0;
	GS_DISPFB1 = GS_SET_DISPFB(fb_base[cur_disp_buf], fbw, psm, 0, 0);
	GS_DISPLAY1 = GS_SET_DISPLAY(width, height, xpos, ypos);
	GS_BGCOLOUR = 0;

	pipeSetDrawFrame(fb_base[cur_draw_buf], fbw, psm, 0);
	pipeSetZBuffer(zbuf_base, zpsm, zbuffer ? 0 : 1);
	pipeSetOrigin(2048 - (width / 2), 2048 - (height / 2));
	pipeSetScissorRect(0, 0, width - 1, height - 1);
	pipeReInit();
	pipeFlush();
}

void gsClearScreen(void)
{
	u32 fbw = (disp_width + 63) & ~63;
	/* Nettoie les 2 framebuffers en noir */
	pipeSetDrawFrame(fb_base[0], fbw, disp_psm, 0);
	pipeRectFlat(0, 0, disp_width, disp_height, 0, 0x80000000);
	if (disp_num_bufs > 1) {
		pipeSetDrawFrame(fb_base[1], fbw, disp_psm, 0);
		pipeRectFlat(0, 0, disp_width, disp_height, 0, 0x80000000);
	}
	pipeSetDrawFrame(fb_base[cur_draw_buf], fbw, disp_psm, 0);
	pipeFlush();
}

void gsSetDisplayPosition(unsigned int xpos, unsigned int ypos)
{
	disp_xpos = xpos;
	disp_ypos = ypos;
	GS_DISPLAY1 = GS_SET_DISPLAY(disp_width, disp_height, xpos, ypos);
}

unsigned int gsGetFrameBufferBase(unsigned int fb_num)
{
	return (fb_num < 3) ? fb_base[fb_num] : 0;
}

unsigned int gsGetTextureBufferBase(void)
{
	return tex_base;
}

unsigned int gsGetCurrentDisplayBuffer(void)
{
	return cur_disp_buf;
}

unsigned int gsGetCurrentDrawBuffer(void)
{
	return cur_draw_buf;
}

void gsSwapBuffers(void)
{
	u32 fbw = (disp_width + 63) & ~63;
	pipeFlush();
	if (disp_num_bufs > 1) {
		u32 tmp = cur_disp_buf;
		cur_disp_buf = cur_draw_buf;
		cur_draw_buf = tmp;
		GS_DISPFB1 = GS_SET_DISPFB(fb_base[cur_disp_buf], fbw, disp_psm, 0, 0);
		pipeSetDrawFrame(fb_base[cur_draw_buf], fbw, disp_psm, 0);
		pipeFlush();
	}
}

int gsIsDrawBufferAvailable(void)
{
	u32 next = (cur_draw_buf + 1) % disp_num_bufs;
	return (next != cur_disp_buf) || !buf_ready[next];
}

int gsIsDisplayBufferAvailable(void)
{
	u32 next = (cur_disp_buf + 1) % disp_num_bufs;
	return buf_ready[next];
}

void gsSetNextDrawBuffer(void)
{
	u32 fbw = (disp_width + 63) & ~63;
	u32 next = (cur_draw_buf + 1) % disp_num_bufs;
	if (disp_num_bufs > 1) {
		cur_draw_buf = next;
		pipeSetDrawFrame(fb_base[cur_draw_buf], fbw, disp_psm, 0);
	}
}

void gsDrawBufferComplete(void)
{
	u32 fbw = (disp_width + 63) & ~63;
	pipeFlush();
	/* Bascule immédiate et propre entre les 2 buffers */
	if (disp_num_bufs > 1) {
		u32 tmp = cur_disp_buf;
		cur_disp_buf = cur_draw_buf;
		cur_draw_buf = tmp;
		GS_DISPFB1 = GS_SET_DISPFB(fb_base[cur_disp_buf], fbw, disp_psm, 0, 0);
		pipeSetDrawFrame(fb_base[cur_draw_buf], fbw, disp_psm, 0);
	}
	buf_ready[cur_disp_buf] = 1;
}

void gsDisplayNextFrame(void)
{
	buf_ready[cur_disp_buf] = 0;
}

unsigned int gsAddVSyncCallback(void (*func_ptr)())
{
	int id = AddIntcHandler(2, (int (*)(int))func_ptr, 0);
	EnableIntc(2);
	return (unsigned int)id;
}

void gsRemoveVSyncCallback(unsigned int RemoveID)
{
	RemoveIntcHandler(2, RemoveID);
}

void gsEnableVSyncCallbacks(void)
{
	EnableIntc(2);
}

void gsDisableVSyncCallbacks(void)
{
	DisableIntc(2);
}

void pipeTextureUpload(unsigned int TBP, int TBW, int xofs, int yofs, int pxlfmt, const unsigned char* tex, int wpxls, int hpxls)
{
	u32 bpp = gsGetBytesPerPixel(pxlfmt);
	u32 bytes = (u32)(wpxls * hpxls) * bpp;
	u32 qwc = (bytes + 15) / 16;
	u64 __attribute__((aligned(64))) pkt[14];
	u64 __attribute__((aligned(64))) chain[6];

	pipeFlush();
	FlushCache(0);

	pkt[0] = DMA_TAG_CNT(5);
	pkt[1] = 0;
	pkt[2] = GIF_SET_TAG(4, 0, 0, 0, 0, 1);
	pkt[3] = 0x0E;
	pkt[4] = GS_SET_BITBLTBUF(0, 0, 0, TBP / 256, TBW / 64, pxlfmt);
	pkt[5] = GS_REG_BITBLTBUF;
	pkt[6] = GS_SET_TRXPOS(0, 0, xofs, yofs, 0);
	pkt[7] = GS_REG_TRXPOS;
	pkt[8] = GS_SET_TRXREG(wpxls, hpxls);
	pkt[9] = GS_REG_TRXREG;
	pkt[10] = GS_SET_TRXDIR(0);
	pkt[11] = GS_REG_TRXDIR;
	pkt[12] = GIF_SET_TAG(qwc, 1, 0, 0, 2, 0);
	pkt[13] = 0;

	chain[0] = DMA_TAG_REF(6, &pkt[0]);
	chain[1] = 0;
	chain[2] = DMA_TAG_REF(qwc, tex);
	chain[3] = 0;
	chain[4] = DMA_TAG_END(0);
	chain[5] = 0;
	dma_send_chain(chain);
}

void pipeTextureDownload(unsigned int TBP, int TBW, int xofs, int yofs, int pxlfmt, unsigned char* tex, int wpxls, int hpxls)
{
	(void)TBP; (void)TBW; (void)xofs; (void)yofs;
	(void)pxlfmt; (void)tex; (void)wpxls; (void)hpxls;
}

void pipeTextureSet(unsigned int tbp, int tbw, int texwidth, int texheight, u32 tpsm, u32 cbp, u32 csm, u32 cbw, u32 cpsm)
{
	(void)cbw;
	pipe_push_ad(GS_REG_TEX0_1, GS_SET_TEX0(tbp / 256, tbw / 64, tpsm, texwidth, texheight, 1, 0, cbp / 256, cpsm, csm, 0, 1));
	pipe_push_ad(GS_REG_TEX1_1, GS_SET_TEX1(0, 0, current_filter, current_filter, 0, 0, 0));
	pipe_push_ad(GS_REG_CLAMP_1, GS_SET_CLAMP(1, 1, 0, 0, 0, 0));
	pipe_push_ad(GS_REG_TEXA, GS_SET_TEXA(0x80, 0, 0x80));
}

void pipeTextureFlush(void)
{
	pipe_push_ad(GS_REG_TEXFLUSH, 0);
}

void pipeSetFilterMethod(int FilterMethod)
{
	current_filter = FilterMethod ? GS_FILTER_LINEAR : GS_FILTER_NEAREST;
}

void pipeSetZTestEnable(int enable)
{
	current_ztest = enable ? 1 : 0;
	pipe_push_ad(GS_REG_TEST_1, GS_SET_TEST(1, 1, 0, 0, 0, 0, current_ztest, current_ztest ? 2 : 1));
}

void pipeSetAlphaEnable(int enable)
{
	current_alpha = enable ? 1 : 0;
	pipe_push_ad(GS_REG_ALPHA_1, GS_SET_ALPHA(0, 1, 0, 1, 0x80));
}

void pipeSetScissorRect(long x1, long y1, long x2, long y2)
{
	pipe_push_ad(GS_REG_SCISSOR_1, GS_SET_SCISSOR(x1, x2, y1, y2));
}

void pipeSetOrigin(int x, int y)
{
	origin_x = x;
	origin_y = y;
	pipe_push_ad(GS_REG_XYOFFSET_1, GS_SET_XYOFFSET(x, y));
}

void pipeSetDither(unsigned long enable)
{
	pipe_push_ad(GS_REG_DTHE, enable ? 1 : 0);
}

void pipeSetColClamp(unsigned long enable)
{
	pipe_push_ad(GS_REG_COLCLAMP, enable ? 1 : 0);
}

void pipeSetPrModeCont(unsigned long enable)
{
	pipe_push_ad(GS_REG_PRMODECONT, enable ? 1 : 0);
}

void pipeSetZBuffer(unsigned long base, int psm, unsigned long mask)
{
	pipe_push_ad(GS_REG_ZBUF_1, GS_SET_ZBUF(base, psm, mask));
}

void pipeSetDrawFrame(unsigned long base, unsigned long width, int psm, unsigned long mask)
{
	pipe_push_ad(GS_REG_FRAME_1, GS_SET_FRAME(base, width, psm, mask));
}

void pipePoint(int x, int y, unsigned z, unsigned colour)
{
	pipe_push_ad(GS_REG_PRIM, GS_SET_PRIM(GS_PRIM_POINT, 0, 0, 0, current_alpha, 0, 0, 0, 0));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)colour));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x, origin_y + y, z));
}

void pipeLine(int x1, int y1, int x2, int y2, unsigned z, unsigned colour)
{
	pipe_push_ad(GS_REG_PRIM, GS_SET_PRIM(GS_PRIM_LINE, 0, 0, 0, current_alpha, 0, 0, 0, 0));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)colour));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x1, origin_y + y1, z));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x2, origin_y + y2, z));
}

void pipeTriangleLine(int x1, int y1, unsigned z1, unsigned c1,
		      int x2, int y2, unsigned z2, unsigned c2,
		      int x3, int y3, unsigned z3, unsigned c3)
{
	pipeLine(x1, y1, x2, y2, z1, c1);
	pipeLine(x2, y2, x3, y3, z2, c2);
	pipeLine(x3, y3, x1, y1, z3, c3);
}

void pipeTriangleFlat(int x1, int y1, unsigned z1,
		      int x2, int y2, unsigned z2,
		      int x3, int y3, unsigned z3, unsigned colour)
{
	pipe_push_ad(GS_REG_PRIM, GS_SET_PRIM(GS_PRIM_TRIANGLE, 0, 0, 0, current_alpha, 0, 0, 0, 0));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)colour));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x1, origin_y + y1, z1));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x2, origin_y + y2, z2));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x3, origin_y + y3, z3));
}

void pipeTriangleGouraud(int x1, int y1, unsigned z1, unsigned c1,
			 int x2, int y2, unsigned z2, unsigned c2,
			 int x3, int y3, unsigned z3, unsigned c3)
{
	pipe_push_ad(GS_REG_PRIM, GS_SET_PRIM(GS_PRIM_TRIANGLE, 1, 0, 0, current_alpha, 0, 0, 0, 0));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c1));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x1, origin_y + y1, z1));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c2));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x2, origin_y + y2, z2));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c3));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x3, origin_y + y3, z3));
}

void pipeTriangleTexture(int x1, int y1, unsigned z1, unsigned u1, unsigned v1,
			 int x2, int y2, unsigned z2, unsigned u2, unsigned v2,
			 int x3, int y3, unsigned z3, unsigned u3, unsigned v3, unsigned colour)
{
	pipe_push_ad(GS_REG_PRIM, GS_SET_PRIM(GS_PRIM_TRIANGLE, 0, 1, 0, current_alpha, 0, 1, 0, 0));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)colour));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u1, v1));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x1, origin_y + y1, z1));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u2, v2));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x2, origin_y + y2, z2));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u3, v3));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x3, origin_y + y3, z3));
}

void pipeTriangleTextureGouraud(int x1, int y1, unsigned z1, unsigned u1, unsigned v1, unsigned c1,
				int x2, int y2, unsigned z2, unsigned u2, unsigned v2, unsigned c2,
				int x3, int y3, unsigned z3, unsigned u3, unsigned v3, unsigned c3)
{
	pipe_push_ad(GS_REG_PRIM, GS_SET_PRIM(GS_PRIM_TRIANGLE, 1, 1, 0, current_alpha, 0, 1, 0, 0));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c1));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u1, v1));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x1, origin_y + y1, z1));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c2));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u2, v2));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x2, origin_y + y2, z2));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c3));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u3, v3));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x3, origin_y + y3, z3));
}

void pipeRectFlat(int x1, int y1, int x2, int y2, unsigned z, unsigned colour)
{
	pipe_push_ad(GS_REG_PRIM, GS_SET_PRIM(GS_PRIM_SPRITE, 0, 0, 0, current_alpha, 0, 0, 0, 0));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)colour));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x1, origin_y + y1, z));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x2, origin_y + y2, z));
}

void pipeRectLine(int x1, int y1, int x2, int y2, unsigned z, unsigned colour)
{
	pipeLine(x1, y1, x2, y1, z, colour);
	pipeLine(x2, y1, x2, y2, z, colour);
	pipeLine(x2, y2, x1, y2, z, colour);
	pipeLine(x1, y2, x1, y1, z, colour);
}

void pipeRectTexture(int x1, int y1, u32 u1, u32 v1,
		     int x2, int y2, u32 u2, u32 v2,
		     u32 z, u32 colour)
{
	pipe_push_ad(GS_REG_PRIM, GS_SET_PRIM(GS_PRIM_SPRITE, 0, 1, 0, current_alpha, 0, 1, 0, 0));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)colour));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u1, v1));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x1, origin_y + y1, z));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u2, v2));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x2, origin_y + y2, z));
}

void pipeRectGouraud(int x1, int y1, unsigned c1,
		     int x2, int y2, unsigned c2, unsigned z)
{
	pipeTriStripGouraud(x1, y1, z, c1, x2, y1, z, c1, x1, y2, z, c2, x2, y2, z, c2);
}

void pipeTriStripGouraud(int x1, int y1, unsigned z1, unsigned c1,
			 int x2, int y2, unsigned z2, unsigned c2,
			 int x3, int y3, unsigned z3, unsigned c3,
			 int x4, int y4, unsigned z4, unsigned c4)
{
	pipe_push_ad(GS_REG_PRIM, GS_SET_PRIM(GS_PRIM_TRIANGLE_STRIP, 1, 0, 0, current_alpha, 0, 0, 0, 0));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c1));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x1, origin_y + y1, z1));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c2));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x2, origin_y + y2, z2));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c3));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x3, origin_y + y3, z3));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c4));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x4, origin_y + y4, z4));
}

void pipeTriStripGouraudTexture(int x1, int y1, unsigned z1, unsigned u1, unsigned v1, unsigned c1,
				int x2, int y2, unsigned z2, unsigned u2, unsigned v2, unsigned c2,
				int x3, int y3, unsigned z3, unsigned u3, unsigned v3, unsigned c3,
				int x4, int y4, unsigned z4, unsigned u4, unsigned v4, unsigned c4)
{
	pipe_push_ad(GS_REG_PRIM, GS_SET_PRIM(GS_PRIM_TRIANGLE_STRIP, 1, 1, 0, current_alpha, 0, 1, 0, 0));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c1));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u1, v1));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x1, origin_y + y1, z1));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c2));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u2, v2));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x2, origin_y + y2, z2));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c3));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u3, v3));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x3, origin_y + y3, z3));
	pipe_push_ad(GS_REG_RGBAQ, GS_SET_COLQ((u64)c4));
	pipe_push_ad(GS_REG_UV, GS_SET_UV(u4, v4));
	pipe_push_ad(GS_REG_XYZ2, GS_SET_XYZ(origin_x + x4, origin_y + y4, z4));
}
