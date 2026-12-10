/*
 * clock_port_gl.c
 * ---------------------------------------------------------------------------
 * Shared engine for the games menu (everything except Breakout, which keeps
 * its own file).
 *
 * Drawing model
 *   Games draw into s_fb, a 1-bit row-major buffer in the game's logical
 *   orientation (so horizontal spans, dither patterns and text are fast byte
 *   operations). Once per frame, after the game logic has run, the buffer is
 *   converted into g_framebuffer (the panel's wire format) and, at the next TE
 *   edge, sent by one full-frame DMA - the method that cured the ghosting in
 *   Breakout. Two refinements save power:
 *     - the shadow buffer is compared with the previous frame; if nothing
 *       changed, neither the conversion nor the SPI transfer happens
 *       (a Tetris piece that sits still for half a second costs ~nothing);
 *     - the game logic runs while the DMA is still clocking out, so the CPU
 *       is awake for one overlapped stretch instead of two serial ones.
 *
 * Frame loop (same structure as Breakout's game_run())
 *       Stop 2 until the TE rising edge (EXTI1)
 *       start the DMA of the frame converted last time (if it changed)
 *       read inputs, run the game, draw into s_fb      <- overlaps the DMA
 *       wait for the DMA, convert s_fb -> g_framebuffer
 *   gl_idle() lets a game say "nothing moves until a click": TE interrupts are
 *   switched off and the MCU sleeps 0.5 s at a time (the button wakes it).
 *
 * Orientations
 *   GL_LANDSCAPE: 250 x 122, logical (x,y) = panel-native (121-y, x) - the
 *                 same mapping as fb_set_pixel(), no need to turn the clock.
 *   GL_PORTRAIT : 122 x 250, logical = native. Turn the clock 90 deg clockwise.
 *                 GAME_FLIP_180=1 rotates the picture for the other direction.
 *
 * Gray levels are ordered-dither (4x4 Bayer) patterns, 17 levels.
 * ---------------------------------------------------------------------------
 */
#include "clock_port_gl.h"

/* ---- Tunables (same values as Breakout) ---------------------------------- */
#if ST7305_GAME_HZ == 25
#define GL_TE_TIMEOUT_TICKS   12U
#else
#define GL_TE_TIMEOUT_TICKS   10U
#endif
#define GL_POLL_TICKS         8U
#define GL_IDLE_TICKS         128U             /* 0.5 s */
#define GL_EXIT_HOLD_TICKS    256U             /* hold the button 1 s */
#define GL_IDLE_EXIT_TICKS    (30U * 256U)     /* 30 s without input  */

/* ---- Buffers ------------------------------------------------------------- */
/* portrait : 250 rows x 20 bytes (x < 122 only; the spare bits stay zero)
   landscape: 132 rows x 32 bytes (rows 122..131 are zero padding that the
              converter reads for the 10 unused panel columns)                */
#define GL_BUF_BYTES   5000U

static uint8_t s_fb[GL_BUF_BYTES]   __attribute__((aligned(4)));
static uint8_t s_prev[GL_BUF_BYTES] __attribute__((aligned(4)));
static uint8_t s_bg[GL_BUF_BYTES]   __attribute__((aligned(4)));
static uint8_t *s_dst = s_fb;

int gl_w = 122;
int gl_h = 250;
static int s_stride = 20;
static uint32_t s_bytes = 250U * 20U;
static gl_orient_t s_orient = GL_PORTRAIT;

static bool s_force = true;        /* send the next frame even if unchanged */
static bool s_pending = false;     /* g_framebuffer holds a frame not yet sent */
static bool s_quit = false;
static bool s_idle_req = false;
static bool s_exit_block = false;
uint32_t gl_frames = 0U;

static uint8_t  s_gray[17][8];
static uint16_t s_spread[256];     /* 8 bits -> 16 bits, bit i to bit 2i */
static bool s_tables_ready = false;
static uint32_t s_rng = 0x12345679U;

/* ---- Patterns ------------------------------------------------------------ */
const uint8_t gl_pat_black[8]   = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
const uint8_t gl_pat_white[8]   = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
const uint8_t gl_pat_hatch[8]   = {0x88, 0x44, 0x22, 0x11, 0x88, 0x44, 0x22, 0x11};
const uint8_t gl_pat_hatch_r[8] = {0x11, 0x22, 0x44, 0x88, 0x11, 0x22, 0x44, 0x88};
const uint8_t gl_pat_hlines[8]  = {0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00};
const uint8_t gl_pat_vlines[8]  = {0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA};
const uint8_t gl_pat_check[8]   = {0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55};
const uint8_t gl_pat_dots[8]    = {0x88, 0x00, 0x22, 0x00, 0x88, 0x00, 0x22, 0x00};
const uint8_t gl_pat_brick[8]   = {0xFF, 0x80, 0x80, 0x80, 0xFF, 0x08, 0x08, 0x08};

static void gl_init_tables(void)
{
  if (s_tables_ready) {
    return;
  }
  static const uint8_t bayer4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  for (int level = 0; level <= 16; ++level) {
    for (int row = 0; row < 8; ++row) {
      uint8_t bits = 0U;
      for (int col = 0; col < 8; ++col) {
        if (level > (int)bayer4[row & 3][col & 3]) {
          bits |= (uint8_t)(0x80U >> col);
        }
      }
      s_gray[level][row] = bits;
    }
  }
  for (int v = 0; v < 256; ++v) {
    uint16_t spread = 0U;
    for (int bit = 0; bit < 8; ++bit) {
      if ((v & (1 << bit)) != 0) {
        spread = (uint16_t)(spread | (1U << (2 * bit)));
      }
    }
    s_spread[v] = spread;
  }
  s_tables_ready = true;
}

const uint8_t *gl_gray(int level)
{
  gl_init_tables();
  if (level < 0) {
    level = 0;
  }
  if (level > 16) {
    level = 16;
  }
  return s_gray[level];
}

/* ---- Random -------------------------------------------------------------- */
uint32_t gl_rand(void)
{
  s_rng ^= s_rng << 13;
  s_rng ^= s_rng >> 17;
  s_rng ^= s_rng << 5;
  return s_rng;
}

int gl_rand_n(int n)
{
  return (n <= 1) ? 0 : (int)((gl_rand() >> 8) % (uint32_t)n);
}

int gl_rand_range(int lo, int hi)
{
  return lo + gl_rand_n((hi - lo) + 1);
}

bool gl_rep(gl_rep_t *r, bool level, uint8_t delay_frames, uint8_t period_frames)
{
  if (!level) {
    r->n = 0U;
    return false;
  }
  uint8_t n = r->n;
  if (n < 255U) {
    r->n = (uint8_t)(n + 1U);
  }
  if (n == 0U) {
    return true;
  }
  if (n < delay_frames) {
    return false;
  }
  return (((uint8_t)(n - delay_frames)) % period_frames) == 0U;
}

/* ---- Orientation / layers ------------------------------------------------ */
static void gl_set_orient(gl_orient_t o)
{
  s_orient = o;
  if (o == GL_PORTRAIT) {
    gl_w = 122;
    gl_h = 250;
    s_stride = 20;
    s_bytes = 250U * 20U;
  } else {
    gl_w = 250;
    gl_h = 122;
    s_stride = 32;
    s_bytes = 132U * 32U;
  }
  memset(s_fb, 0, sizeof(s_fb));
  memset(s_bg, 0, sizeof(s_bg));
  memset(s_prev, 0, sizeof(s_prev));
  s_dst = s_fb;
  s_force = true;
}

uint8_t *gl_row_ptr(int y)
{
  return s_dst + (y * s_stride);
}

void gl_clear(void)
{
  memset(s_dst, 0, s_bytes);
}

void gl_draw_to_bg(bool bg)
{
  s_dst = bg ? s_bg : s_fb;
}

void gl_save_bg(void)
{
  memcpy(s_bg, s_fb, s_bytes);
}

void gl_restore_bg(void)
{
  memcpy(s_fb, s_bg, s_bytes);
}

void gl_bg_scroll_left(int n)
{
  while (n > 0) {
    int s = (n > 7) ? 7 : n;
    n -= s;
    for (int y = 0; y < gl_h; ++y) {
      uint8_t *row = s_bg + (y * s_stride);
      for (int b = 0; b < (s_stride - 1); ++b) {
        row[b] = (uint8_t)((row[b] << s) | (row[b + 1] >> (8 - s)));
      }
      row[s_stride - 1] = (uint8_t)(row[s_stride - 1] << s);
    }
  }
}

/* ---- Pixels and spans ---------------------------------------------------- */
void gl_pset(int x, int y, int op)
{
  if (((unsigned)x >= (unsigned)gl_w) || ((unsigned)y >= (unsigned)gl_h)) {
    return;
  }
  uint8_t *p = s_dst + (y * s_stride) + (x >> 3);
  uint8_t m = (uint8_t)(0x80U >> (x & 7));
  if (op == GL_SET) {
    *p |= m;
  } else if (op == GL_CLR) {
    *p &= (uint8_t)~m;
  } else {
    *p ^= m;
  }
}

bool gl_pget(int x, int y)
{
  if (((unsigned)x >= (unsigned)gl_w) || ((unsigned)y >= (unsigned)gl_h)) {
    return false;
  }
  return (s_fb[(y * s_stride) + (x >> 3)] & (0x80U >> (x & 7))) != 0U;
}

bool gl_bg_pget(int x, int y)
{
  if (((unsigned)x >= (unsigned)gl_w) || ((unsigned)y >= (unsigned)gl_h)) {
    return false;
  }
  return (s_bg[(y * s_stride) + (x >> 3)] & (0x80U >> (x & 7))) != 0U;
}

enum { M_COPY = 0, M_OR, M_XOR, M_ANDN };

static inline void apply_byte(uint8_t *p, uint8_t m, uint8_t pat, int mode)
{
  switch (mode) {
    case M_COPY: *p = (uint8_t)((*p & (uint8_t)~m) | (pat & m)); break;
    case M_OR:   *p |= (uint8_t)(pat & m); break;
    case M_XOR:  *p ^= (uint8_t)(pat & m); break;
    default:     *p &= (uint8_t)~(pat & m); break;
  }
}

/* Inclusive span, clipped here. `pat` is the 8-pixel pattern byte for this row;
   byte-aligned, so the pattern is anchored to the screen. */
static void span(int x0, int x1, int y, uint8_t pat, int mode)
{
  if ((y < 0) || (y >= gl_h)) {
    return;
  }
  if (x0 < 0) {
    x0 = 0;
  }
  if (x1 >= gl_w) {
    x1 = gl_w - 1;
  }
  if (x0 > x1) {
    return;
  }
  uint8_t *row = s_dst + (y * s_stride);
  int b0 = x0 >> 3;
  int b1 = x1 >> 3;
  uint8_t m0 = (uint8_t)(0xFFU >> (x0 & 7));
  uint8_t m1 = (uint8_t)(0xFFU << (7 - (x1 & 7)));
  if (b0 == b1) {
    apply_byte(row + b0, (uint8_t)(m0 & m1), pat, mode);
    return;
  }
  apply_byte(row + b0, m0, pat, mode);
  for (int b = b0 + 1; b < b1; ++b) {
    apply_byte(row + b, 0xFFU, pat, mode);
  }
  apply_byte(row + b1, m1, pat, mode);
}

static void fill_mode(int x, int y, int w, int h, const uint8_t *pat, int mode)
{
  for (int i = 0; i < h; ++i) {
    span(x, x + w - 1, y + i, pat[(y + i) & 7], mode);
  }
}

void gl_fill(int x, int y, int w, int h, const uint8_t *pat)     { fill_mode(x, y, w, h, pat, M_COPY); }
void gl_fill_or(int x, int y, int w, int h, const uint8_t *pat)  { fill_mode(x, y, w, h, pat, M_OR); }
void gl_fill_clr(int x, int y, int w, int h, const uint8_t *pat) { fill_mode(x, y, w, h, pat, M_ANDN); }

static void solid_rect(int x, int y, int w, int h, int op)
{
  int mode = (op == GL_XOR) ? M_XOR : M_COPY;
  uint8_t pat = (op == GL_CLR) ? 0x00U : 0xFFU;
  for (int i = 0; i < h; ++i) {
    span(x, x + w - 1, y + i, pat, mode);
  }
}

void gl_hline(int x, int y, int w, int op)
{
  solid_rect(x, y, w, 1, op);
}

void gl_vline(int x, int y, int h, int op)
{
  for (int i = 0; i < h; ++i) {
    gl_pset(x, y + i, op);
  }
}

void gl_vfill_phase(int x, int y, int h, const uint8_t *pat, int phase)
{
  int shift = 7 - (phase & 7);
  for (int i = 0; i < h; ++i) {
    int yy = y + i;
    gl_pset(x, yy, (((pat[yy & 7] >> shift) & 1U) != 0U) ? GL_SET : GL_CLR);
  }
}

void gl_rect(int x, int y, int w, int h, int op)
{
  if ((w <= 0) || (h <= 0)) {
    return;
  }
  solid_rect(x, y, w, 1, op);
  if (h > 1) {
    solid_rect(x, y + h - 1, w, 1, op);
  }
  for (int i = 1; i < (h - 1); ++i) {
    gl_pset(x, y + i, op);
    if (w > 1) {
      gl_pset(x + w - 1, y + i, op);
    }
  }
}

void gl_line(int x0, int y0, int x1, int y1, int op)
{
  int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
  int dy = (y1 > y0) ? (y0 - y1) : (y1 - y0);      /* negative */
  int sx = (x0 < x1) ? 1 : -1;
  int sy = (y0 < y1) ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    gl_pset(x0, y0, op);
    if ((x0 == x1) && (y0 == y1)) {
      break;
    }
    int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
}

void gl_circle(int cx, int cy, int r, int op)
{
  int x = r;
  int y = 0;
  int err = 1 - r;
  while (x >= y) {
    gl_pset(cx + x, cy + y, op); gl_pset(cx - x, cy + y, op);
    gl_pset(cx + x, cy - y, op); gl_pset(cx - x, cy - y, op);
    gl_pset(cx + y, cy + x, op); gl_pset(cx - y, cy + x, op);
    gl_pset(cx + y, cy - x, op); gl_pset(cx - y, cy - x, op);
    ++y;
    if (err < 0) {
      err += (2 * y) + 1;
    } else {
      --x;
      err += (2 * (y - x)) + 1;
    }
  }
}

void gl_disc(int cx, int cy, int r, const uint8_t *pat)
{
  for (int dy = -r; dy <= r; ++dy) {
    int dx = (int)(sqrtf((float)((r * r) - (dy * dy)) + 0.25f) + 0.5f);
    if (dx > r) {
      dx = r;
    }
    span(cx - dx, cx + dx, cy + dy, pat[(cy + dy) & 7], M_COPY);
  }
}

/* ---- Text ---------------------------------------------------------------- */
/* Columns, bit 0 = top row. ASCII 0x20 .. 0x5F. */
static const uint8_t k_font[64][5] = {
  {0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5F, 0x00, 0x00}, {0x00, 0x07, 0x00, 0x07, 0x00}, {0x14, 0x7F, 0x14, 0x7F, 0x14},
  {0x24, 0x2A, 0x7F, 0x2A, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62}, {0x36, 0x49, 0x55, 0x22, 0x50}, {0x00, 0x05, 0x03, 0x00, 0x00},
  {0x00, 0x1C, 0x22, 0x41, 0x00}, {0x00, 0x41, 0x22, 0x1C, 0x00}, {0x14, 0x08, 0x3E, 0x08, 0x14}, {0x08, 0x08, 0x3E, 0x08, 0x08},
  {0x00, 0x50, 0x30, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x60, 0x60, 0x00, 0x00}, {0x20, 0x10, 0x08, 0x04, 0x02},
  {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00}, {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4B, 0x31},
  {0x18, 0x14, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3C, 0x4A, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},
  {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1E}, {0x00, 0x36, 0x36, 0x00, 0x00}, {0x00, 0x56, 0x36, 0x00, 0x00},
  {0x08, 0x14, 0x22, 0x41, 0x00}, {0x14, 0x14, 0x14, 0x14, 0x14}, {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x51, 0x09, 0x06},
  {0x32, 0x49, 0x79, 0x41, 0x3E}, {0x7E, 0x11, 0x11, 0x11, 0x7E}, {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22},
  {0x7F, 0x41, 0x41, 0x22, 0x1C}, {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 0x09, 0x09, 0x09, 0x01}, {0x3E, 0x41, 0x49, 0x49, 0x7A},
  {0x7F, 0x08, 0x08, 0x08, 0x7F}, {0x00, 0x41, 0x7F, 0x41, 0x00}, {0x20, 0x40, 0x41, 0x3F, 0x01}, {0x7F, 0x08, 0x14, 0x22, 0x41},
  {0x7F, 0x40, 0x40, 0x40, 0x40}, {0x7F, 0x02, 0x0C, 0x02, 0x7F}, {0x7F, 0x04, 0x08, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E},
  {0x7F, 0x09, 0x09, 0x09, 0x06}, {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 0x09, 0x19, 0x29, 0x46}, {0x46, 0x49, 0x49, 0x49, 0x31},
  {0x01, 0x01, 0x7F, 0x01, 0x01}, {0x3F, 0x40, 0x40, 0x40, 0x3F}, {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F},
  {0x63, 0x14, 0x08, 0x14, 0x63}, {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}, {0x00, 0x7F, 0x41, 0x41, 0x00},
  {0x02, 0x04, 0x08, 0x10, 0x20}, {0x00, 0x41, 0x41, 0x7F, 0x00}, {0x04, 0x02, 0x01, 0x02, 0x04}, {0x40, 0x40, 0x40, 0x40, 0x40}
};

int gl_text_w(const char *s, int scale)
{
  int n = (int)strlen(s);
  return (n > 0) ? (((n * 6) - 1) * scale) : 0;
}

int gl_text(int x, int y, const char *s, int scale, int op)
{
  int x0 = x;
  for (; *s != '\0'; ++s) {
    int c = (unsigned char)*s;
    if ((c >= 'a') && (c <= 'z')) {
      c = c - 'a' + 'A';
    }
    if ((c >= 0x20) && (c <= 0x5F)) {
      const uint8_t *g = k_font[c - 0x20];
      for (int col = 0; col < 5; ++col) {
        for (int row = 0; row < 7; ++row) {
          if ((g[col] & (1U << row)) != 0U) {
            if (scale == 1) {
              gl_pset(x + col, y + row, op);
            } else {
              solid_rect(x + (col * scale), y + (row * scale), scale, scale, op);
            }
          }
        }
      }
    }
    x += 6 * scale;
  }
  return x - x0 - scale;
}

void gl_text_c(int y, const char *s, int scale, int op)
{
  gl_text((gl_w - gl_text_w(s, scale)) / 2, y, s, scale, op);
}

void gl_text_box(int x, int y, const char *s, int scale)
{
  int w = gl_text_w(s, scale) + 6;
  int h = (7 * scale) + 6;
  solid_rect(x, y, w, h, GL_CLR);
  gl_rect(x, y, w, h, GL_SET);
  gl_text(x + 3, y + 3, s, scale, GL_SET);
}

void gl_banner(int y, const char *title, const char *line1, const char *line2)
{
  int w = 0;
  int h = 8;
  if (title != NULL) {
    w = gl_text_w(title, 2);
    h += 18;
  }
  if ((line1 != NULL) && (gl_text_w(line1, 1) > w)) {
    w = gl_text_w(line1, 1);
  }
  if ((line2 != NULL) && (gl_text_w(line2, 1) > w)) {
    w = gl_text_w(line2, 1);
  }
  h += ((line1 != NULL) ? 10 : 0) + ((line2 != NULL) ? 10 : 0);
  w += 12;
  int x = (gl_w - w) / 2;
  solid_rect(x, y, w, h, GL_CLR);
  gl_rect(x, y, w, h, GL_SET);
  gl_rect(x + 2, y + 2, w - 4, h - 4, GL_SET);
  int ty = y + 5;
  if (title != NULL) {
    gl_text_c(ty, title, 2, GL_SET);
    ty += 18;
  }
  if (line1 != NULL) {
    gl_text_c(ty, line1, 1, GL_SET);
    ty += 10;
  }
  if (line2 != NULL) {
    gl_text_c(ty, line2, 1, GL_SET);
  }
}

void gl_sprite(int x, int y, const char *const *rows, int h)
{
  for (int r = 0; r < h; ++r) {
    const char *p = rows[r];
    for (int c = 0; p[c] != '\0'; ++c) {
      if (p[c] == 'X') {
        gl_pset(x + c, y + r, GL_SET);
      } else if (p[c] == 'o') {
        gl_pset(x + c, y + r, GL_CLR);
      }
    }
  }
}

/* ---- Shadow buffer -> panel wire format ----------------------------------- */
/* Panel byte (row pair r, byte j) = 4 RAM columns x 2 rows, MSB first:
     col0/row0, col0/row1, col1/row0, col1/row1, ... col3/row1
   RAM column = native x + PANEL_X_OFFSET (10). */

#if !GAME_FLIP_180
/* Portrait: native (x,y) = logical (x,y). Row A = native row 2r, B = 2r+1.
   The row is first shifted right by 10 bits (the unused RAM columns) so that
   nibble j of the shifted row is exactly RAM columns 4j..4j+3, then the two
   rows are bit-interleaved through a 256-entry spread table. */
static void convert_portrait(void)
{
  for (int r = 0; r < (int)PANEL_RASET_BLOCKS; ++r) {
    const uint8_t *ra = s_fb + ((2 * r) * 20);
    const uint8_t *rb = ra + 20;
    uint8_t *o = &g_framebuffer[r * (int)PANEL_BYTES_PER_ROWPAIR];
    for (int i = 0; i < 17; ++i) {
      uint8_t a = (uint8_t)((((i >= 2) ? (ra[i - 2] & 3U) : 0U) << 6) | ((i >= 1) ? (ra[i - 1] >> 2) : 0U));
      uint8_t b = (uint8_t)((((i >= 2) ? (rb[i - 2] & 3U) : 0U) << 6) | ((i >= 1) ? (rb[i - 1] >> 2) : 0U));
      uint16_t v = (uint16_t)((s_spread[a] << 1) | s_spread[b]);
      o[2 * i] = (uint8_t)(v >> 8);
      if (i < 16) {
        o[(2 * i) + 1] = (uint8_t)(v & 0xFFU);
      }
    }
  }
}
#else
/* Portrait rotated 180 degrees: native (x,y) = logical (121-x, 249-y). */
static uint8_t rev8(uint8_t v)
{
  v = (uint8_t)(((v & 0xF0U) >> 4) | ((v & 0x0FU) << 4));
  v = (uint8_t)(((v & 0xCCU) >> 2) | ((v & 0x33U) << 2));
  v = (uint8_t)(((v & 0xAAU) >> 1) | ((v & 0x55U) << 1));
  return v;
}

/* byte i of the reversed row: row bits 124-8i .. 131-8i, bit-reversed */
static uint8_t flip_byte(const uint8_t *row, int i)
{
  uint32_t hi = ((15 - i) >= 0) ? row[15 - i] : 0U;      /* low nibble used  */
  uint32_t lo = ((16 - i) >= 0) ? row[16 - i] : 0U;      /* high nibble used */
  return rev8((uint8_t)((hi << 4) | (lo >> 4)));
}

static void convert_portrait(void)
{
  for (int r = 0; r < (int)PANEL_RASET_BLOCKS; ++r) {
    const uint8_t *ra = s_fb + ((249 - (2 * r)) * 20);
    const uint8_t *rb = s_fb + ((248 - (2 * r)) * 20);
    uint8_t *o = &g_framebuffer[r * (int)PANEL_BYTES_PER_ROWPAIR];
    for (int i = 0; i < 17; ++i) {
      uint16_t v = (uint16_t)((s_spread[flip_byte(ra, i)] << 1) | s_spread[flip_byte(rb, i)]);
      o[2 * i] = (uint8_t)(v >> 8);
      if (i < 16) {
        o[(2 * i) + 1] = (uint8_t)(v & 0xFFU);
      }
    }
  }
}
#endif

/* Landscape: native (x,y) = (121 - ly, lx). A panel byte holds logical rows
   y = 131-4j-k (k = 0..3, with 10 padding rows above 121) and the two logical
   columns x = 2r, 2r+1: a 4 x 2-bit transpose of four source bytes. */
static void convert_landscape(void)
{
  for (int j = 0; j < (int)PANEL_CASET_BLOCKS * 3; ++j) {
    const uint8_t *r0 = s_fb + ((131 - (4 * j)) * 32);
    const uint8_t *r1 = r0 - 32;
    const uint8_t *r2 = r1 - 32;
    const uint8_t *r3 = r2 - 32;
    uint8_t *o = &g_framebuffer[j];
    for (int bx = 0; bx < 32; ++bx) {
      uint32_t b0 = r0[bx];
      uint32_t b1 = r1[bx];
      uint32_t b2 = r2[bx];
      uint32_t b3 = r3[bx];
      int count = (bx == 31) ? 1 : 4;       /* row pairs are 0..124 */
      for (int i = 0; i < count; ++i) {
        int s = 6 - (2 * i);
        o[((4 * bx) + i) * (int)PANEL_BYTES_PER_ROWPAIR] =
          (uint8_t)((((b0 >> s) & 3U) << 6) | (((b1 >> s) & 3U) << 4) | (((b2 >> s) & 3U) << 2) | ((b3 >> s) & 3U));
      }
    }
  }
}

/* Converts the shadow buffer if it differs from the last frame sent. */
static void present(void)
{
  const uint32_t *a = (const uint32_t *)(const void *)s_fb;
  const uint32_t *b = (const uint32_t *)(const void *)s_prev;
  uint32_t words = s_bytes / 4U;
  bool same = !s_force;
  for (uint32_t i = 0U; same && (i < words); ++i) {
    if (a[i] != b[i]) {
      same = false;
    }
  }
  if (same) {
    return;
  }
  memcpy(s_prev, s_fb, s_bytes);
  if (s_orient == GL_PORTRAIT) {
    convert_portrait();
  } else {
    convert_landscape();
  }
  s_pending = true;
  s_force = false;
}

/* ---- Loop ---------------------------------------------------------------- */
static void wait_for_dma(void)
{
  while (!spi_dma_complete) {
    CLEAR_BIT(SCB->SCR, SCB_SCR_SLEEPDEEP_Msk);
    __WFI();
  }
}

void gl_quit(void)       { s_quit = true; }
void gl_idle(void)       { s_idle_req = true; }
void gl_exit_block(void) { s_exit_block = true; }

void gl_pins_init(void)
{
  GPIO_InitTypeDef pin_cfg = {0};
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  pin_cfg.Mode = GPIO_MODE_INPUT;
  pin_cfg.Pull = GPIO_PULLUP;
  pin_cfg.Speed = GPIO_SPEED_FREQ_LOW;
  pin_cfg.Pin = GPIO_PIN_9;                     /* slight right */
  HAL_GPIO_Init(GPIOA, &pin_cfg);
  pin_cfg.Pin = GPIO_PIN_3 | GPIO_PIN_12;       /* slight left, BTN_A */
  HAL_GPIO_Init(GPIOB, &pin_cfg);
}

void gl_session_begin(void)
{
  gl_pins_init();
  gl_init_tables();
  s_rng ^= (rtc_subsec_ticks() * 2654435761U) | 1U;
  if (s_rng == 0U) {
    s_rng = 0x12345679U;
  }
  st7305_init_game();
  g_te_edges = 0U;
  g_te_timeouts = 0U;
  s_force = true;
  s_pending = false;
}

void gl_session_end(void)
{
  for (int i = 0; i < 30; ++i) {
    if (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_8) != GPIO_PIN_RESET) {
      break;
    }
    (void)sleep_stop2_until(rtc_subsec_ticks(), GL_POLL_TICKS, false);
  }
  st7305_te_enable(false);
  st7305_init();
  fb_clear();
  st7305_refresh();
  wait_for_dma();
}

typedef struct {
  bool left, right, slow_left, slow_right, button, btn_a;
} raw_inputs_t;

static raw_inputs_t read_raw(void)
{
  raw_inputs_t r;
  bool hard_a = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_3) == GPIO_PIN_RESET);    /* "left" in handle_ui() */
  bool hard_b = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_6) == GPIO_PIN_RESET);    /* "right" */
  bool soft_a = (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_3) == GPIO_PIN_RESET);    /* slight left */
  bool soft_b = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_9) == GPIO_PIN_RESET);    /* slight right */
  bool any_a = hard_a || soft_a;
  bool any_b = hard_b || soft_b;
  bool slow_a = soft_a && !hard_a;
  bool slow_b = soft_b && !hard_b;
#if GAME_WHEEL_REVERSE
  r.left = any_b;  r.right = any_a;  r.slow_left = slow_b;  r.slow_right = slow_a;
#else
  r.left = any_a;  r.right = any_b;  r.slow_left = slow_a;  r.slow_right = slow_b;
#endif
  r.button = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_8) == GPIO_PIN_RESET);
  r.btn_a = (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_12) == GPIO_PIN_RESET);
  return r;
}

game_exit_t gl_run(const gl_game_t *g)
{
  game_exit_t result = GAME_EXIT_MENU;
  uint32_t now_ticks = 0U;
  uint32_t last_activity = 0U;
  uint32_t down_ticks = 0U;
  uint32_t mark;
  bool left_prev = false;
  bool right_prev = false;
  bool button_prev = false;
  bool synced = false;
  uint16_t held = 0U;
  bool dma_busy = false;
  gl_input_t in;

  gl_init_tables();
  gl_set_orient(g->orient);
  s_quit = false;
  s_idle_req = false;
  s_exit_block = false;
  gl_frames = 0U;
  memset(&in, 0, sizeof(in));

  g->start();
  present();                               /* first frame: forced */
  mark = rtc_subsec_ticks();

  bool btn_a_prev = false;
  bool armed = !read_raw().button;         /* ignore the press that selected the game */

  for (;;) {
    /* 1. TE edge, then start sending what the last pass prepared. */
    if (!synced) {
      now_ticks += rtc_ticks_elapsed(&mark);
      st7305_te_enable(true);
      (void)sleep_stop2_until_te(mark, GL_TE_TIMEOUT_TICKS);
      synced = true;
    }
    dma_busy = false;
    if (s_pending) {
      st7305_refresh();
      s_pending = false;
      dma_busy = true;
    }
    now_ticks += rtc_ticks_elapsed(&mark);

    /* 2. Inputs. */
    raw_inputs_t raw = read_raw();
    bool raw_left = raw.left;
    bool raw_right = raw.right;
    bool raw_button = raw.button;
    in.left = raw_left;
    in.right = raw_right;
    in.slow_left = raw.slow_left;
    in.slow_right = raw.slow_right;
    in.btn_a = raw.btn_a;
    in.btn_a_press = raw.btn_a && !btn_a_prev;
    btn_a_prev = raw.btn_a;
    in.left_press = raw_left && !left_prev;
    in.right_press = raw_right && !right_prev;
    left_prev = raw_left;
    right_prev = raw_right;
    in.press = false;
    in.click = false;
    in.released_after = 0U;

    if (raw_left || raw_right || raw_button || raw.btn_a) {
      last_activity = now_ticks;
    }
    if (!armed) {
      if (!raw_button) {
        armed = true;
      }
      in.button = false;
      button_prev = false;
      held = 0U;
    } else {
      in.button = raw_button;
      if (raw_button && !button_prev) {
        down_ticks = now_ticks;
        in.press = true;
        held = 0U;
      }
      if (raw_button) {
        if (held < 65535U) {
          ++held;
        }
        if (!s_exit_block && ((now_ticks - down_ticks) >= GL_EXIT_HOLD_TICKS)) {
          result = GAME_EXIT_MENU;
          break;
        }
      } else if (button_prev) {
        in.released_after = held;
        in.click = ((now_ticks - down_ticks) < GL_EXIT_HOLD_TICKS);
        held = 0U;
      }
      button_prev = raw_button;
    }
    in.held = held;

    if ((now_ticks - last_activity) >= GL_IDLE_EXIT_TICKS) {
      result = GAME_EXIT_IDLE;
      break;
    }

    /* 3. Game logic and drawing (overlaps the DMA). */
    s_exit_block = false;
    ++gl_frames;
    g->frame(&in);
    if (s_quit) {
      result = GAME_EXIT_MENU;
      break;
    }

    /* 4. The DMA reads g_framebuffer, so it must be done before converting. */
    if (dma_busy) {
      wait_for_dma();
      dma_busy = false;
    }
    present();

    /* 5. Wait for the next frame. */
    bool idle = s_idle_req && !s_pending && !raw_button && !raw.btn_a && !raw_left && !raw_right;
    s_idle_req = false;
    if (idle) {
      st7305_te_enable(false);
      (void)sleep_stop2_until(mark, GL_IDLE_TICKS, true);
      synced = false;
    } else {
      (void)sleep_stop2_until_te(mark, GL_TE_TIMEOUT_TICKS);
      synced = true;
    }
  }

  if (dma_busy) {
    wait_for_dma();         /* left the loop with this frame's DMA still running */
  }
  s_pending = false;
  return result;
}
