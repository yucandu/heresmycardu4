/*
 * clock_port_game.c
 * ---------------------------------------------------------------------------
 * Portrait Breakout for the 122 x 250 ST7305 (menu entry "Breakout").
 *
 * Orientation
 *   The panel RAM is portrait-native (122 wide x 250 tall) and the clock faces
 *   rotate it into a 250 x 122 landscape canvas. The game does NOT use that
 *   canvas: it draws straight into g_framebuffer with native coordinates, so
 *   turn the clock 90 degrees clockwise from its normal reading position. If
 *   you would rather turn it the other way, build with GAME_FLIP_180=1 (the
 *   whole picture is rotated 180 degrees). GAME_WHEEL_REVERSE=1 swaps the
 *   thumbwheel directions.
 *
 * Controls
 *   thumbwheel (PA3 / PA6)  move the paddle (hold = faster)
 *   push button (PA8)       short press: launch the ball / play again
 *                           hold 1 s:    leave the game
 *
 * Frame timing and tearing (TE on PB1)
 *   The game is locked to the panel. The panel runs in High Power Mode at
 *   ST7305_GAME_HZ (25.5 Hz by default, 32 Hz optional) and its TE output pulses
 *   high during every vertical blank. Each loop iteration is:
 *       Stop 2 until the TE rising edge  (EXTI1 wakes the MCU)
 *       send the windows prepared last frame   <- inside the blank, ahead of the scan
 *       read inputs, run physics, draw into g_framebuffer   <- during the scan
 *   Because the RAM write starts at the edge and is far faster than the scan,
 *   the panel never shows half an old / half a new frame, and the game and
 *   panel rates can't beat against each other. The windows are sent in
 *   ascending row order so the write pointer stays ahead of the read pointer.
 *   If TE does not arrive within GAME_TE_TIMEOUT_TICKS (wiring, 0x35 not
 *   accepted) the wait falls back to the RTC and the game still runs, a little
 *   slower and unsynchronised; g_te_timeouts counts those.
 *
 * Power
 *   - HPM at the lowest rate that is in the 24-30 fps range.
 *   - The framebuffer is updated incrementally and only the changed panel
 *     blocks are sent (a few dozen bytes per frame) instead of the whole
 *     4125-byte frame. The panel keeps its own RAM and rescans it itself.
 *   - Between frames the MCU is in Stop 2, woken by TE, so the CPU only runs
 *     for the ~1 ms of input, physics, drawing and SPI per frame.
 *   - Game-over screen: nothing animates, so the TE interrupt is switched off
 *     (otherwise it would wake the MCU 25 times a second for nothing) and the MCU
 *     sleeps 0.5 s at a time; the push button wakes it at once through its EXTI.
 *   - 30 s without any input leaves the game, which puts the panel back into
 *     0.25 Hz LPM (st7305_init()) and returns to the clock face.
 *
 * Timing
 *   Durations (button hold, inactivity) are counted in RTC ticks (1/256 s)
 *   because SysTick does not run in Stop 2, so HAL_GetTick() is not usable here.
 * ---------------------------------------------------------------------------
 */
#include "clock_port.h"

/* ---- Tunables ------------------------------------------------------------ */
/* If no TE edge shows up this long after the previous frame, give up waiting
   for it. Must be longer than one panel frame: 25.5 Hz = 10.04 ticks (1/256 s),
   32 Hz = 8.0 ticks. */
#if ST7305_GAME_HZ == 25
#define GAME_TE_TIMEOUT_TICKS   12U
#else
#define GAME_TE_TIMEOUT_TICKS   10U
#endif
#define GAME_POLL_TICKS         8U               /* ~30 ms polling steps     */
#define GAME_IDLE_TICKS         128U             /* 0.5 s: game-over wait    */
#define GAME_EXIT_HOLD_TICKS    256U             /* hold the button 1 s      */
#define GAME_IDLE_EXIT_TICKS    (30U * 256U)     /* 30 s without input       */

#ifndef GAME_FLIP_180
#define GAME_FLIP_180           0
#endif
#ifndef GAME_WHEEL_REVERSE
#define GAME_WHEEL_REVERSE      0
#endif

/* ---- Playfield (native portrait pixels) --------------------------------- */
#define FIELD_W                 122
#define FIELD_H                 250
_Static_assert(FIELD_W == PANEL_NATIVE_W, "playfield width must match the panel");
_Static_assert(FIELD_H == PANEL_NATIVE_H, "playfield height must match the panel");

#define HUD_LINE_Y              11               /* rule under the HUD       */
#define CEILING_Y               13               /* ball bounces off this y  */

#define BRICK_COLS              8
#define BRICK_ROWS_MAX          8
#define BRICK_X0                5
#define BRICK_Y0                34
#define BRICK_PITCH_X           14               /* 13 px brick + 1 px gap   */
#define BRICK_PITCH_Y           8                /*  7 px brick + 1 px gap   */
#define BRICK_W                 13
#define BRICK_H                 7

#define PADDLE_Y                236
#define PADDLE_H                4
#define PADDLE_SPEED_MIN        3                /* px per frame             */
#define PADDLE_SPEED_MAX        7
#define PADDLE_SPEED_SLOW       1                /* slight switch only       */
#define PADDLE_COAST_FRAMES     2                /* keep gliding after a tap */

#define BALL_SIZE               5
#define BALL_MAX_STEP           2.0f             /* px per collision substep */

/* Speeds below are px per frame at 25.5 fps; they are scaled so the ball covers
   the same distance per second whichever panel rate (= frame rate) is used. */
#define GAME_SPEED_SCALE        ((ST7305_GAME_HZ == 25) ? 1.0f : 0.8f)
#define SPEED_BASE              3.0f             /* level 1                   */
#define SPEED_PER_LEVEL         0.25f
#define SPEED_BASE_MAX          4.5f
#define SPEED_MAX               5.5f
#define SPEED_PER_BRICK         0.03f            /* ramp within a level       */
#define MIN_VX_FRACTION         0.20f            /* of speed: no endless vertical rally   */
#define MIN_VY_FRACTION         0.30f            /* of speed: no endless horizontal rally */
#define BOUNCE_JITTER           0.12f            /* +/- fraction of speed on a paddle hit */

#define LIVES_START             3
#define BANNER_Y                118             /* serve banner: y 118..153  */
#define BANNER_H                36

typedef enum {
  GS_SERVE = 0,    /* ball sits on the paddle, waiting for a click */
  GS_PLAY,
  GS_OVER
} game_state_t;

typedef struct {
  bool left;          /* hard OR slight switch of the direction */
  bool right;
  bool slow_left;     /* only the slight switch: nudge the paddle slowly */
  bool slow_right;
  bool button;        /* centre push button (PA8) */
  bool btn_a;         /* extra button (PB12): works while the wheel is held */
} game_inputs_t;

/* A rectangle in panel blocks (see st7305_refresh_blocks()). */
typedef struct {
  uint8_t c0;
  uint8_t c1;
  uint8_t r0;
  uint8_t r1;
} block_rect_t;

/* ---- Game state ---------------------------------------------------------- */
static game_state_t s_state;
static uint8_t s_bricks[BRICK_ROWS_MAX][BRICK_COLS];   /* 0 empty, 1 solid, 2 two-hit */
static int s_brick_rows;
static int s_bricks_left;
static int s_level;
static int s_lives;
static uint32_t s_score;
static uint32_t s_best = 0U;           /* kept until the next reset */
static bool s_score_dirty;

static int s_paddle_x;
static int s_paddle_w;
static int s_paddle_dir;
static int s_paddle_hold;
static bool s_paddle_slow;             /* last direction came from the slight switch only */
static int s_paddle_coast;
static int s_paddle_drawn_x;
static int s_paddle_drawn_w;
static bool s_paddle_drawn;

static float s_ball_x;                 /* top-left corner, px */
static float s_ball_y;
static float s_vx;                     /* px per frame */
static float s_vy;
static int s_ball_drawn_x;
static int s_ball_drawn_y;
static bool s_ball_drawn;

static float s_speed_base;
static int s_bricks_hit_level;
static bool s_speed_changed;
static bool s_nudge_right;             /* alternates the launch side */
static uint32_t s_rng;                 /* xorshift32 state, seeded from the RTC */

/* ---- Display bookkeeping ------------------------------------------------- */
#define DIRTY_MAX               6
static block_rect_t s_dirty[DIRTY_MAX];
static int s_dirty_count;
static bool s_full_refresh;

/* ---- 5x7 font ------------------------------------------------------------ */
/* One byte per column, bit 0 = top row. Digits and capitals only. */
static const uint8_t font_digits[10][5] = {
  {0x3E, 0x51, 0x49, 0x45, 0x3E},   /* 0 */
  {0x00, 0x42, 0x7F, 0x40, 0x00},   /* 1 */
  {0x42, 0x61, 0x51, 0x49, 0x46},   /* 2 */
  {0x21, 0x41, 0x45, 0x4B, 0x31},   /* 3 */
  {0x18, 0x14, 0x12, 0x7F, 0x10},   /* 4 */
  {0x27, 0x45, 0x45, 0x45, 0x39},   /* 5 */
  {0x3C, 0x4A, 0x49, 0x49, 0x30},   /* 6 */
  {0x01, 0x71, 0x09, 0x05, 0x03},   /* 7 */
  {0x36, 0x49, 0x49, 0x49, 0x36},   /* 8 */
  {0x06, 0x49, 0x49, 0x29, 0x1E}    /* 9 */
};

static const uint8_t font_letters[26][5] = {
  {0x7E, 0x11, 0x11, 0x11, 0x7E},   /* A */
  {0x7F, 0x49, 0x49, 0x49, 0x36},   /* B */
  {0x3E, 0x41, 0x41, 0x41, 0x22},   /* C */
  {0x7F, 0x41, 0x41, 0x22, 0x1C},   /* D */
  {0x7F, 0x49, 0x49, 0x49, 0x41},   /* E */
  {0x7F, 0x09, 0x09, 0x09, 0x01},   /* F */
  {0x3E, 0x41, 0x49, 0x49, 0x7A},   /* G */
  {0x7F, 0x08, 0x08, 0x08, 0x7F},   /* H */
  {0x00, 0x41, 0x7F, 0x41, 0x00},   /* I */
  {0x20, 0x40, 0x41, 0x3F, 0x01},   /* J */
  {0x7F, 0x08, 0x14, 0x22, 0x41},   /* K */
  {0x7F, 0x40, 0x40, 0x40, 0x40},   /* L */
  {0x7F, 0x02, 0x0C, 0x02, 0x7F},   /* M */
  {0x7F, 0x04, 0x08, 0x10, 0x7F},   /* N */
  {0x3E, 0x41, 0x41, 0x41, 0x3E},   /* O */
  {0x7F, 0x09, 0x09, 0x09, 0x06},   /* P */
  {0x3E, 0x41, 0x51, 0x21, 0x5E},   /* Q */
  {0x7F, 0x09, 0x19, 0x29, 0x46},   /* R */
  {0x46, 0x49, 0x49, 0x49, 0x31},   /* S */
  {0x01, 0x01, 0x7F, 0x01, 0x01},   /* T */
  {0x3F, 0x40, 0x40, 0x40, 0x3F},   /* U */
  {0x1F, 0x20, 0x40, 0x20, 0x1F},   /* V */
  {0x3F, 0x40, 0x38, 0x40, 0x3F},   /* W */
  {0x63, 0x14, 0x08, 0x14, 0x63},   /* X */
  {0x07, 0x08, 0x70, 0x08, 0x07},   /* Y */
  {0x61, 0x51, 0x49, 0x45, 0x43}    /* Z */
};

static const uint8_t font_equals[5] = {0x14, 0x14, 0x14, 0x14, 0x14};
static const uint8_t font_dash[5]   = {0x08, 0x08, 0x08, 0x08, 0x08};

#define TEXT_ADVANCE            6
#define TEXT_HEIGHT             7

/* ---- Small helpers ------------------------------------------------------- */
static int imin(int a, int b)
{
  return (a < b) ? a : b;
}

static int imax(int a, int b)
{
  return (a > b) ? a : b;
}

static int iclamp(int value, int low, int high)
{
  return imax(low, imin(value, high));
}

/* ---- Framebuffer drawing (native coordinates) ---------------------------- */

/* Game coordinates -> native panel coordinates for a clipped, inclusive
   rectangle. Identity unless GAME_FLIP_180 is set. */
static void game_to_native(int x0, int y0, int x1, int y1,
                           int *nx0, int *ny0, int *nx1, int *ny1)
{
#if GAME_FLIP_180
  *nx0 = (FIELD_W - 1) - x1;
  *nx1 = (FIELD_W - 1) - x0;
  *ny0 = (FIELD_H - 1) - y1;
  *ny1 = (FIELD_H - 1) - y0;
#else
  *nx0 = x0;
  *nx1 = x1;
  *ny0 = y0;
  *ny1 = y1;
#endif
}

/* Same bit packing as fb_set_pixel() in clock_port_display.c, but taking
   native (portrait) coordinates directly. */
static void gfb_set_pixel(int x, int y, uint8_t on)
{
  if ((x < 0) || (x >= FIELD_W) || (y < 0) || (y >= FIELD_H)) {
    return;
  }

  int nx0;
  int ny0;
  int nx1;
  int ny1;
  game_to_native(x, y, x, y, &nx0, &ny0, &nx1, &ny1);

  uint16_t col = (uint16_t)(nx0 + (int)PANEL_X_OFFSET);
  uint32_t byte_pos = ((uint32_t)(ny0 >> 1) * PANEL_BYTES_PER_ROWPAIR) + (uint32_t)(col >> 2);
  uint8_t bit = (uint8_t)(1U << (7U - ((((uint32_t)col & 0x03U) << 1) + ((uint32_t)ny0 & 0x01U))));

  if (on != 0U) {
    g_framebuffer[byte_pos] |= bit;
  } else {
    g_framebuffer[byte_pos] &= (uint8_t)~bit;
  }
}

/* Rectangle fill using the byte-wise fb_draw_rect(). That function works in
   the 250 x 122 landscape canvas, where logical (x, y) = native (121 - y, x),
   so a native rectangle (nx, ny, w, h) is the logical rectangle
   (ny, 122 - nx - w, h, w). */
static void gfb_fill_rect(int x, int y, int w, int h, uint8_t on)
{
  if ((w <= 0) || (h <= 0)) {
    return;
  }
  int x0 = imax(x, 0);
  int y0 = imax(y, 0);
  int x1 = imin(x + w - 1, FIELD_W - 1);
  int y1 = imin(y + h - 1, FIELD_H - 1);
  if ((x0 > x1) || (y0 > y1)) {
    return;
  }

  int nx0;
  int ny0;
  int nx1;
  int ny1;
  game_to_native(x0, y0, x1, y1, &nx0, &ny0, &nx1, &ny1);

  int native_w = (nx1 - nx0) + 1;
  int native_h = (ny1 - ny0) + 1;
  fb_draw_rect((uint16_t)ny0, (uint16_t)(FIELD_W - nx0 - native_w),
               (uint16_t)native_h, (uint16_t)native_w, on);
}

static const uint8_t *glyph_lookup(char c)
{
  if ((c >= '0') && (c <= '9')) {
    return font_digits[c - '0'];
  }
  if ((c >= 'A') && (c <= 'Z')) {
    return font_letters[c - 'A'];
  }
  if (c == '=') {
    return font_equals;
  }
  if (c == '-') {
    return font_dash;
  }
  return NULL;   /* space and anything unknown draw nothing */
}

static void gfb_draw_char(int x, int y, char c, uint8_t on)
{
  const uint8_t *glyph = glyph_lookup(c);
  if (glyph == NULL) {
    return;
  }
  for (int col = 0; col < 5; ++col) {
    for (int row = 0; row < TEXT_HEIGHT; ++row) {
      if ((glyph[col] & (uint8_t)(1U << row)) != 0U) {
        gfb_set_pixel(x + col, y + row, on);
      }
    }
  }
}

static int text_width(const char *text)
{
  int length = (int)strlen(text);
  return (length > 0) ? ((length * TEXT_ADVANCE) - 1) : 0;
}

static void gfb_draw_text(int x, int y, const char *text)
{
  while (*text != '\0') {
    gfb_draw_char(x, y, *text, 1U);
    x += TEXT_ADVANCE;
    ++text;
  }
}

static void gfb_draw_text_centered(int y, const char *text)
{
  gfb_draw_text((FIELD_W - text_width(text)) / 2, y, text);
}

/* ---- Dirty-block tracking ------------------------------------------------ */

static bool blocks_touch(const block_rect_t *a, const block_rect_t *b)
{
  return ((int)a->c0 <= ((int)b->c1 + 1)) && ((int)b->c0 <= ((int)a->c1 + 1)) &&
         ((int)a->r0 <= ((int)b->r1 + 1)) && ((int)b->r0 <= ((int)a->r1 + 1));
}

static void blocks_union(block_rect_t *into, const block_rect_t *other)
{
  if (other->c0 < into->c0) { into->c0 = other->c0; }
  if (other->c1 > into->c1) { into->c1 = other->c1; }
  if (other->r0 < into->r0) { into->r0 = other->r0; }
  if (other->r1 > into->r1) { into->r1 = other->r1; }
}

/* Records that the pixel rectangle (game coordinates) changed. Rectangles whose
   panel blocks overlap or touch are merged, so the ball and paddle moving a few
   pixels collapse into one small window each. */
static void dirty_add(int x, int y, int w, int h)
{
  if (s_full_refresh) {
    return;   /* the whole frame is going out anyway */
  }
  int x0 = imax(x, 0);
  int y0 = imax(y, 0);
  int x1 = imin(x + w - 1, FIELD_W - 1);
  int y1 = imin(y + h - 1, FIELD_H - 1);
  if ((x0 > x1) || (y0 > y1)) {
    return;
  }

  int nx0;
  int ny0;
  int nx1;
  int ny1;
  game_to_native(x0, y0, x1, y1, &nx0, &ny0, &nx1, &ny1);

  block_rect_t added;
  added.c0 = (uint8_t)((nx0 + (int)PANEL_X_OFFSET) / 12);
  added.c1 = (uint8_t)((nx1 + (int)PANEL_X_OFFSET) / 12);
  added.r0 = (uint8_t)(ny0 / 2);
  added.r1 = (uint8_t)(ny1 / 2);

  for (int i = 0; i < s_dirty_count; ++i) {
    if (blocks_touch(&s_dirty[i], &added)) {
      blocks_union(&s_dirty[i], &added);
      return;
    }
  }
  if (s_dirty_count < DIRTY_MAX) {
    s_dirty[s_dirty_count] = added;
    ++s_dirty_count;
  } else {
    /* List full: fold into the first entry. Rare, and only costs a few
       extra bytes. */
    blocks_union(&s_dirty[0], &added);
  }
}

static void wait_for_dma(void)
{
  while (!spi_dma_complete) {
    /* Plain Sleep until the DMA-complete interrupt, as in main(). */
    CLEAR_BIT(SCB->SCR, SCB_SCR_SLEEPDEEP_Msk);
    __WFI();
  }
}

/* Sends whatever changed. Call it right after the TE edge. A full refresh goes
   out by DMA from g_framebuffer (4.1 ms, still far faster than the scan);
   otherwise each dirty block rectangle goes out as one window, top rows first so
   the write pointer stays ahead of the panel's read pointer. */
#define GAME_FORCE_FULL_FRAME 0

static void flush_display(void)
{
#if GAME_FORCE_FULL_FRAME
  st7305_refresh();
  wait_for_dma();
  s_full_refresh = false;
  s_dirty_count = 0;
  return;
#endif
  /* ...existing code unchanged... */
  if (s_full_refresh) {
    st7305_refresh();
    wait_for_dma();
    s_full_refresh = false;
    s_dirty_count = 0;
    return;
  }

  /* Insertion sort by first row; at most DIRTY_MAX entries. */
  for (int i = 1; i < s_dirty_count; ++i) {
    block_rect_t item = s_dirty[i];
    int j = i - 1;
    while ((j >= 0) && (s_dirty[j].r0 > item.r0)) {
      s_dirty[j + 1] = s_dirty[j];
      --j;
    }
    s_dirty[j + 1] = item;
  }
  for (int i = 0; i < s_dirty_count; ++i) {
    st7305_refresh_blocks(s_dirty[i].c0, s_dirty[i].c1, s_dirty[i].r0, s_dirty[i].r1);
  }
  s_dirty_count = 0;
}

/* ---- Bricks -------------------------------------------------------------- */

static void brick_position(int col, int row, int *x, int *y)
{
  *x = BRICK_X0 + (col * BRICK_PITCH_X);
  *y = BRICK_Y0 + (row * BRICK_PITCH_Y);
}

/* Draws one brick in its current state: empty (erased), solid, or the hollow
   outline of a brick that still needs two hits. */
static void draw_brick(int col, int row)
{
  int x;
  int y;
  brick_position(col, row, &x, &y);

  gfb_fill_rect(x, y, BRICK_W, BRICK_H, 0U);
  uint8_t hits = s_bricks[row][col];
  if (hits == 1U) {
    gfb_fill_rect(x, y, BRICK_W, BRICK_H, 1U);
  } else if (hits >= 2U) {
    gfb_fill_rect(x, y, BRICK_W, 1, 1U);
    gfb_fill_rect(x, y + BRICK_H - 1, BRICK_W, 1, 1U);
    gfb_fill_rect(x, y, 1, BRICK_H, 1U);
    gfb_fill_rect(x + BRICK_W - 1, y, 1, BRICK_H, 1U);
  }
  dirty_add(x, y, BRICK_W, BRICK_H);
}

static void draw_all_bricks(void)
{
  for (int row = 0; row < s_brick_rows; ++row) {
    for (int col = 0; col < BRICK_COLS; ++col) {
      draw_brick(col, row);
    }
  }
}

/* Floor division for a pixel offset into the brick grid: anything left of or
   above the grid gives -1. */
static int grid_cell(int offset, int pitch)
{
  return (offset < 0) ? -1 : (offset / pitch);
}

/* Finds a brick overlapping the ball's rectangle. The whole pitch cell (brick
   plus its 1 px gap) counts as the brick, so the ball cannot slip through
   the gaps. */
static bool ball_overlaps_brick(int *hit_col, int *hit_row)
{
  int x0 = (int)s_ball_x;
  int y0 = (int)s_ball_y;
  int x1 = x0 + BALL_SIZE - 1;
  int y1 = y0 + BALL_SIZE - 1;

  int col_first = imax(grid_cell(x0 - BRICK_X0, BRICK_PITCH_X), 0);
  int col_last = imin(grid_cell(x1 - BRICK_X0, BRICK_PITCH_X), BRICK_COLS - 1);
  int row_first = imax(grid_cell(y0 - BRICK_Y0, BRICK_PITCH_Y), 0);
  int row_last = imin(grid_cell(y1 - BRICK_Y0, BRICK_PITCH_Y), s_brick_rows - 1);

  for (int row = row_first; row <= row_last; ++row) {
    for (int col = col_first; col <= col_last; ++col) {
      if (s_bricks[row][col] != 0U) {
        *hit_col = col;
        *hit_row = row;
        return true;
      }
    }
  }
  return false;
}

static void brick_hit(int col, int row)
{
  if (s_bricks[row][col] >= 2U) {
    s_bricks[row][col] = 1U;
    s_score += 5U;
  } else {
    s_bricks[row][col] = 0U;
    --s_bricks_left;
    s_score += 10U * (uint32_t)(s_brick_rows - row);
  }
  ++s_bricks_hit_level;
  s_speed_changed = true;
  s_score_dirty = true;
  draw_brick(col, row);
}

/* ---- HUD ----------------------------------------------------------------- */

static void hud_draw_rule(void)
{
  gfb_fill_rect(0, HUD_LINE_Y, FIELD_W, 1, 1U);
}

static void hud_draw_score(void)
{
  char text[12];
  snprintf(text, sizeof(text), "%lu", (unsigned long)s_score);
  gfb_fill_rect(0, 0, 46, HUD_LINE_Y, 0U);
  gfb_draw_text(2, 2, text);
  dirty_add(0, 0, 46, HUD_LINE_Y);
}

static void hud_draw_level(void)
{
  char text[8];
  snprintf(text, sizeof(text), "L%d", s_level);
  gfb_fill_rect(48, 0, 28, HUD_LINE_Y, 0U);
  gfb_draw_text(FIELD_W / 2 - 6, 2, text);
  dirty_add(48, 0, 28, HUD_LINE_Y);
}

static void draw_ball_shape(int x, int y, uint8_t on)
{
  /* 5x5 with the corners cut: a 3x5 and a 5x3 rectangle. */
  gfb_fill_rect(x + 1, y, BALL_SIZE - 2, BALL_SIZE, on);
  gfb_fill_rect(x, y + 1, BALL_SIZE, BALL_SIZE - 2, on);
}

static void hud_draw_lives(void)
{
  gfb_fill_rect(FIELD_W - 30, 0, 30, HUD_LINE_Y, 0U);
  for (int i = 0; i < s_lives; ++i) {
    draw_ball_shape(FIELD_W - 8 - (i * 8), 3, 1U);
  }
  dirty_add(FIELD_W - 30, 0, 30, HUD_LINE_Y);
}

/* ---- Sprites ------------------------------------------------------------- */

static void erase_ball(void)
{
  if (s_ball_drawn) {
    draw_ball_shape(s_ball_drawn_x, s_ball_drawn_y, 0U);
    dirty_add(s_ball_drawn_x, s_ball_drawn_y, BALL_SIZE, BALL_SIZE);
    s_ball_drawn = false;
  }
}

static void erase_paddle(void)
{
  if (s_paddle_drawn) {
    gfb_fill_rect(s_paddle_drawn_x, PADDLE_Y, s_paddle_drawn_w, PADDLE_H, 0U);
    dirty_add(s_paddle_drawn_x, PADDLE_Y, s_paddle_drawn_w, PADDLE_H);
    s_paddle_drawn = false;
  }
}

/* End-of-frame sprite update. Anything that moved is erased first (ball, then
   paddle) and only then redrawn (paddle, then ball), so an erase can never
   punch a hole in a sprite drawn this same frame. Unchanged sprites cost
   nothing: no pixels touched, no window sent. */
static void sprites_render(void)
{
  int ball_x = (int)s_ball_x;
  int ball_y = (int)s_ball_y;
  bool ball_moved = !s_ball_drawn || (ball_x != s_ball_drawn_x) || (ball_y != s_ball_drawn_y);
  bool paddle_moved = !s_paddle_drawn || (s_paddle_x != s_paddle_drawn_x) || (s_paddle_w != s_paddle_drawn_w);

  if (ball_moved) {
    erase_ball();
  }
  if (paddle_moved) {
    erase_paddle();
  }
  if (paddle_moved) {
    gfb_fill_rect(s_paddle_x, PADDLE_Y, s_paddle_w, PADDLE_H, 1U);
    dirty_add(s_paddle_x, PADDLE_Y, s_paddle_w, PADDLE_H);
    s_paddle_drawn_x = s_paddle_x;
    s_paddle_drawn_w = s_paddle_w;
    s_paddle_drawn = true;
  }
  if (ball_moved) {
    draw_ball_shape(ball_x, ball_y, 1U);
    dirty_add(ball_x, ball_y, BALL_SIZE, BALL_SIZE);
    s_ball_drawn_x = ball_x;
    s_ball_drawn_y = ball_y;
    s_ball_drawn = true;
  }
}

/* ---- Level / game setup -------------------------------------------------- */

static void level_setup(int level)
{
  s_level = level;
  s_brick_rows = imin(4 + level, BRICK_ROWS_MAX);              /* L1: 5 rows ... L4+: 8 */
  int hard_rows = imin(level - 1, 3);                          /* two-hit rows on top   */

  memset(s_bricks, 0, sizeof(s_bricks));
  for (int row = 0; row < s_brick_rows; ++row) {
    for (int col = 0; col < BRICK_COLS; ++col) {
      s_bricks[row][col] = (row < hard_rows) ? 2U : 1U;
    }
  }
  s_bricks_left = s_brick_rows * BRICK_COLS;
  s_bricks_hit_level = 0;
  s_paddle_w = imax(28 - (2 * (level - 1)), 16);
  s_speed_base = SPEED_BASE + (SPEED_PER_LEVEL * (float)(level - 1));
  if (s_speed_base > SPEED_BASE_MAX) {
    s_speed_base = SPEED_BASE_MAX;
  }
  s_paddle_x = (FIELD_W - s_paddle_w) / 2;
  s_paddle_dir = 0;
  s_paddle_hold = 0;
  s_paddle_coast = 0;
}

static float current_speed(void)
{
  float speed = s_speed_base + (SPEED_PER_BRICK * (float)s_bricks_hit_level);
  if (speed > SPEED_MAX) {
    speed = SPEED_MAX;
  }
  return speed * GAME_SPEED_SCALE;
}

/* Small PRNG, only used to vary the bounce angle a little so a rally can't
   settle into an endless identical loop. Returns -1.0 .. +1.0. */
static float rng_signed_unit(void)
{
  s_rng ^= s_rng << 13;
  s_rng ^= s_rng >> 17;
  s_rng ^= s_rng << 5;
  return ((float)(s_rng & 0xFFFFU) / 32767.5f) - 1.0f;
}

static void ball_attach_to_paddle(void)
{
  s_ball_x = (float)(s_paddle_x + ((s_paddle_w - BALL_SIZE) / 2));
  s_ball_y = (float)(PADDLE_Y - BALL_SIZE);
  s_vx = 0.0f;
  s_vy = 0.0f;
}

/* Whole scene from scratch, sent as one full-frame DMA refresh. Used at the
   start of the game and of every level, and for the game-over screen. */
static void scene_begin(void)
{
  fb_clear();
  s_full_refresh = true;
  s_dirty_count = 0;
  s_ball_drawn = false;
  s_paddle_drawn = false;
}

static void scene_draw_playfield(void)
{
  hud_draw_rule();
  hud_draw_score();
  hud_draw_level();
  hud_draw_lives();
  draw_all_bricks();
  ball_attach_to_paddle();
  sprites_render();
}

static void serve_banner_draw(bool show_level)
{
  char text[12];
  if (show_level) {
    snprintf(text, sizeof(text), "LEVEL %d", s_level);
    gfb_draw_text_centered(BANNER_Y + 4, text);
  }
  gfb_draw_text_centered(BANNER_Y + 20, "CLICK TO LAUNCH");
}

static void serve_banner_erase(void)
{
  gfb_fill_rect(0, BANNER_Y, FIELD_W, BANNER_H, 0U);
  dirty_add(0, BANNER_Y, FIELD_W, BANNER_H);
}

static void game_new(void)
{
  s_score = 0U;
  s_lives = LIVES_START;
  s_score_dirty = false;
  level_setup(1);
  scene_begin();
  scene_draw_playfield();
  serve_banner_draw(false);
  s_state = GS_SERVE;
}

static void level_next(void)
{
  level_setup(s_level + 1);
  scene_begin();
  scene_draw_playfield();
  serve_banner_draw(true);
  s_state = GS_SERVE;
}

static void game_over_draw(void)
{
  char text[20];

  if (s_score > s_best) {
    s_best = s_score;
  }
  scene_begin();
  gfb_draw_text_centered(80, "GAME OVER");
  snprintf(text, sizeof(text), "SCORE %lu", (unsigned long)s_score);
  gfb_draw_text_centered(104, text);
  snprintf(text, sizeof(text), "BEST %lu", (unsigned long)s_best);
  gfb_draw_text_centered(118, text);
  gfb_draw_text_centered(156, "CLICK = AGAIN");
  gfb_draw_text_centered(170, "HOLD = EXIT");
  s_state = GS_OVER;
}

/* ---- Physics ------------------------------------------------------------- */

/* Scales the velocity vector to `speed` px per frame, keeping its direction. */
static void ball_apply_speed(float speed)
{
  float magnitude = sqrtf((s_vx * s_vx) + (s_vy * s_vy));
  if (magnitude > 0.01f) {
    float scale = speed / magnitude;
    s_vx *= scale;
    s_vy *= scale;
  }
}

/* Keeps the ball from settling into a (nearly) horizontal rally. */
static void ball_keep_vy_alive(void)
{
  float speed = current_speed();
  float min_vy = speed * MIN_VY_FRACTION;
  if (fabsf(s_vy) < min_vy) {
    s_vy = (s_vy < 0.0f) ? -min_vy : min_vy;
    float remaining = (speed * speed) - (s_vy * s_vy);
    float vx_mag = (remaining > 0.0f) ? sqrtf(remaining) : 0.0f;
    s_vx = (s_vx < 0.0f) ? -vx_mag : vx_mag;
  }
}

/* Paddle bounce: the exit angle depends on where the ball struck. Dead centre
   goes (almost) straight up, the edges send it out at about 53 degrees. */
static void ball_bounce_off_paddle(void)
{
  float speed = current_speed();
  float ball_center = s_ball_x + ((float)BALL_SIZE * 0.5f);
  float paddle_center = (float)s_paddle_x + ((float)s_paddle_w * 0.5f);
  float half_span = ((float)s_paddle_w * 0.5f) + ((float)BALL_SIZE * 0.5f);
  float offset = (ball_center - paddle_center) / half_span;
  if (offset > 1.0f) {
    offset = 1.0f;
  }
  if (offset < -1.0f) {
    offset = -1.0f;
  }

  float vx = (offset * speed * 0.8f) + (rng_signed_unit() * BOUNCE_JITTER * speed);
  float min_vx = speed * MIN_VX_FRACTION;
  if (fabsf(vx) < min_vx) {
    vx = s_nudge_right ? min_vx : -min_vx;
    s_nudge_right = !s_nudge_right;
  }
  if (vx > (speed * 0.9f)) {
    vx = speed * 0.9f;
  }
  if (vx < -(speed * 0.9f)) {
    vx = -(speed * 0.9f);
  }
  s_vx = vx;
  s_vy = -sqrtf((speed * speed) - (vx * vx));
  s_ball_y = (float)(PADDLE_Y - BALL_SIZE);
}

static void ball_launch(void)
{
  float speed = current_speed();
  float vx = s_nudge_right ? (speed * 0.5f) : -(speed * 0.5f);
  s_nudge_right = !s_nudge_right;
  s_vx = vx;
  s_vy = -sqrtf((speed * speed) - (vx * vx));
}

static bool ball_hits_paddle(void)
{
  if (s_vy <= 0.0f) {
    return false;
  }
  bool overlap_y = ((s_ball_y + (float)BALL_SIZE) > (float)PADDLE_Y) &&
                   (s_ball_y < (float)(PADDLE_Y + PADDLE_H));
  bool overlap_x = ((s_ball_x + (float)BALL_SIZE) > (float)s_paddle_x) &&
                   (s_ball_x < (float)(s_paddle_x + s_paddle_w));
  return overlap_y && overlap_x;
}

/* Advances the ball one frame in substeps of at most BALL_MAX_STEP pixels per
   axis (so it can never skip over a brick or the paddle), moving X then Y in
   each substep so the axis that ran into something is the axis that bounces.
   Returns true if the ball was lost off the bottom. */
static bool ball_advance(void)
{
  float longest = fmaxf(fabsf(s_vx), fabsf(s_vy));
  int steps = (int)ceilf(longest / BALL_MAX_STEP);
  if (steps < 1) {
    steps = 1;
  }

  for (int i = 0; i < steps; ++i) {
    float step_x = s_vx / (float)steps;
    int hit_col = 0;
    int hit_row = 0;

    /* --- X axis --- */
    float prev_x = s_ball_x;
    s_ball_x += step_x;
    if (s_ball_x < 0.0f) {
      s_ball_x = 0.0f;
      s_vx = -s_vx;
    } else if ((s_ball_x + (float)BALL_SIZE) > (float)FIELD_W) {
      s_ball_x = (float)(FIELD_W - BALL_SIZE);
      s_vx = -s_vx;
    } else if (ball_overlaps_brick(&hit_col, &hit_row)) {
      brick_hit(hit_col, hit_row);
      s_ball_x = prev_x;          /* exact restore, not "subtract the step" */
      s_vx = -s_vx;
    }

    /* --- Y axis --- */
    float step_y = s_vy / (float)steps;
    float prev_y = s_ball_y;
    s_ball_y += step_y;
    if (s_ball_y < (float)CEILING_Y) {
      s_ball_y = (float)CEILING_Y;
      s_vy = -s_vy;
    } else if (ball_overlaps_brick(&hit_col, &hit_row)) {
      brick_hit(hit_col, hit_row);
      s_ball_y = prev_y;
      s_vy = -s_vy;
    } else if (ball_hits_paddle()) {
      ball_bounce_off_paddle();
    } else if (s_ball_y > (float)(PADDLE_Y + PADDLE_H + 4)) {
      return true;
    }
  }
  return false;
}

/* ---- Per-state frame logic ----------------------------------------------- */

static void paddle_update(const game_inputs_t *in)
{
  int dir = 0;
  if (in->right) {
    dir += 1;
  }
  if (in->left) {
    dir -= 1;
  }

  if (dir != 0) {
    s_paddle_slow = (dir > 0) ? in->slow_right : in->slow_left;
    if (dir == s_paddle_dir) {
      if (s_paddle_hold < 100) {
        ++s_paddle_hold;
      }
    } else {
      s_paddle_dir = dir;
      s_paddle_hold = 0;
    }
    s_paddle_coast = PADDLE_COAST_FRAMES;
  } else if (s_paddle_coast > 0) {
    /* Switch released: keep gliding a couple of frames, so a short tap
       that falls between two polls still moves the paddle. */
    --s_paddle_coast;
    dir = s_paddle_dir;
  } else {
    s_paddle_dir = 0;
    s_paddle_hold = 0;
  }

  if (dir != 0) {
    int speed = iclamp(PADDLE_SPEED_MIN + (s_paddle_hold / 2), PADDLE_SPEED_MIN, PADDLE_SPEED_MAX);
    if (s_paddle_slow) {
      speed = PADDLE_SPEED_SLOW;              /* slight switch: fine positioning */
    }
    speed = imax((int)((float)speed * GAME_SPEED_SCALE + 0.5f), 1);
    s_paddle_x = iclamp(s_paddle_x + (dir * speed), 0, FIELD_W - s_paddle_w);
  }
}

static void hud_refresh_if_needed(void)
{
  if (s_score_dirty) {
    hud_draw_score();
    s_score_dirty = false;
  }
}

static void serve_step(const game_inputs_t *in, bool click)
{
  paddle_update(in);
  ball_attach_to_paddle();

  if (click || in->btn_a) {
    serve_banner_erase();
    ball_launch();
    s_state = GS_PLAY;
  }
  sprites_render();
}

static void play_step(const game_inputs_t *in)
{
  paddle_update(in);
  s_speed_changed = false;

  bool lost = ball_advance();

  if (s_speed_changed) {
    ball_apply_speed(current_speed());
    ball_keep_vy_alive();
  } else if (fabsf(s_vy) < (current_speed() * MIN_VY_FRACTION)) {
    ball_keep_vy_alive();
  }
  hud_refresh_if_needed();

  if (s_bricks_left <= 0) {
    level_next();
    return;
  }

  if (lost) {
    --s_lives;
    erase_ball();
    if (s_lives <= 0) {
      game_over_draw();
      return;
    }
    hud_draw_lives();
    ball_attach_to_paddle();
    serve_banner_draw(false);
    dirty_add(0, BANNER_Y, FIELD_W, BANNER_H);
    s_state = GS_SERVE;
  }
  sprites_render();
}

static void over_step(bool click)
{
  if (click) {
    game_new();
  }
}

/* ---- Entry point --------------------------------------------------------- */

static game_inputs_t read_inputs(void)
{
  game_inputs_t in;
  bool hard_a = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_3) == GPIO_PIN_RESET);    /* "left" in handle_ui() */
  bool hard_b = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_6) == GPIO_PIN_RESET);    /* "right" in handle_ui() */
  bool soft_a = (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_3) == GPIO_PIN_RESET);    /* slight left  */
  bool soft_b = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_9) == GPIO_PIN_RESET);    /* slight right */
  bool wheel_a = hard_a || soft_a;
  bool wheel_b = hard_b || soft_b;
  bool slow_a = soft_a && !hard_a;
  bool slow_b = soft_b && !hard_b;
#if GAME_WHEEL_REVERSE
  in.left = wheel_b;
  in.right = wheel_a;
  in.slow_left = slow_b;
  in.slow_right = slow_a;
#else
  in.left = wheel_a;
  in.right = wheel_b;
  in.slow_left = slow_a;
  in.slow_right = slow_b;
#endif
  in.btn_a = (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_12) == GPIO_PIN_RESET);
  in.button = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_8) == GPIO_PIN_RESET);
  return in;
}

/* Back to the low-power clock configuration: full re-init into LPM, then a
   blank frame, so the menu/clock face that main() draws next starts from a
   clean panel. */
static void game_leave(void)
{
  /* Don't hand a still-held button back to the menu as a fresh press: wait
     (bounded, ~1 s) for it to be released. */
  for (int i = 0; i < 30; ++i) {
    if (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_8) != GPIO_PIN_RESET) {
      break;
    }
    (void)sleep_stop2_until(rtc_subsec_ticks(), GAME_POLL_TICKS, false);
  }

  st7305_te_enable(false);
  st7305_init();
  fb_clear();
  st7305_refresh();
  wait_for_dma();
}

game_exit_t game_run(void)
{
  game_exit_t result = GAME_EXIT_MENU;
  uint32_t now_ticks = 0U;                 /* game clock, RTC ticks */
  uint32_t last_activity_ticks = 0U;
  uint32_t button_down_ticks = 0U;
  uint32_t mark_ticks;
  bool button_prev = false;
  bool button_armed;
  bool te_synced = false;                  /* true: we are at a TE edge */

  s_rng = (rtc_subsec_ticks() * 2654435761U) | 1U;
  st7305_init_game();
  game_new();                              /* draws the first scene into the framebuffer */
  mark_ticks = rtc_subsec_ticks();
  g_te_edges = 0U;
  g_te_timeouts = 0U;

  /* The press that selected "Breakout" in the menu may still be down. Ignore
     the button until it has been released once. */
  button_armed = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_8) != GPIO_PIN_RESET);

  for (;;) {
    /* 1. Get to a TE edge, then send what the previous pass prepared. Normal
          frames arrive here already woken by TE; the first frame, and the first
          one after the game-over idle, have to wait for it once. */
    if (!te_synced) {
      /* Bring the mark up to date first (the idle sleep was long), or the
         timeout below would already have expired. */
      now_ticks += rtc_ticks_elapsed(&mark_ticks);
      st7305_te_enable(true);
      (void)sleep_stop2_until_te(mark_ticks, GAME_TE_TIMEOUT_TICKS);
      te_synced = true;
    }
    flush_display();

    /* 2. Game clock. */
    now_ticks += rtc_ticks_elapsed(&mark_ticks);

    /* 3. Input. */
    game_inputs_t in = read_inputs();
    bool click = false;

    if (in.left || in.right || in.button || in.btn_a) {
      last_activity_ticks = now_ticks;
    }

    if (!button_armed) {
      if (!in.button) {
        button_armed = true;
      }
      button_prev = false;
    } else {
      if (in.button && !button_prev) {
        button_down_ticks = now_ticks;
      }
      if (in.button && ((now_ticks - button_down_ticks) >= GAME_EXIT_HOLD_TICKS)) {
        result = GAME_EXIT_MENU;
        break;
      }
      if (!in.button && button_prev) {
        click = true;   /* released before the hold time was reached */
      }
      button_prev = in.button;
    }

    if ((now_ticks - last_activity_ticks) >= GAME_IDLE_EXIT_TICKS) {
      result = GAME_EXIT_IDLE;
      break;
    }

    /* 4. Game logic and drawing into g_framebuffer. Nothing is sent yet; this
          runs while the panel is scanning, and the result goes out at the next
          TE edge. */
    switch (s_state) {
      case GS_SERVE:
        serve_step(&in, click);
        break;
      case GS_PLAY:
        play_step(&in);
        break;
      case GS_OVER:
      default:
        over_step(click);
        break;
    }

    /* 5. Wait for the next frame. Game-over with nothing held: nothing will
          change, so stop the TE interrupt and sleep in long chunks that only the
          button cuts short. Anything else: Stop 2 until the next TE edge. */
    bool idle_screen = (s_state == GS_OVER) && !s_full_refresh &&
                       !in.button && !in.left && !in.right;
    if (idle_screen) {
      st7305_te_enable(false);
      (void)sleep_stop2_until(mark_ticks, GAME_IDLE_TICKS, true);
      te_synced = false;
    } else {
      /* If no TE edge comes (see the header comment) this returns on the RTC
         timeout and the game simply carries on at that rate. */
      (void)sleep_stop2_until_te(mark_ticks, GAME_TE_TIMEOUT_TICKS);
      te_synced = true;
    }
  }

  game_leave();
  return result;
}
