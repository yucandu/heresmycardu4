/*
 * game_dino.c - Chrome T-Rex runner (landscape, no need to turn the clock)
 *
 * Port of AlexIII's t-rex-duino (as used in st730529esp32.cpp) to the 122 x 250
 * panel, in plain C so the project does not need C++. The gameplay code, the
 * page-format blitter and the pixel-perfect collision test are ported line for
 * line from engine.h / TrexPlayer.h / Ground.h / Cactus.h / Pterodactyl.h /
 * HeartLive.h, and they use the very same assets headers' bitmaps (width, height,
 * then 8-row "pages", bit 0 = top row).
 *
 *   BTN_A or push button   jump   (BTN_A can be pressed while ducking)
 *   thumbwheel either way  duck
 *
 * Screen mapping: the game's 128 x 64 canvas is shown at an exact 2x
 * (integer scale keeps every sprite crisp and the scrolling even), cropped to
 * the 250 x 122 landscape panel: the right 3 columns (where obstacles spawn,
 * off the visible edge anyway) and the top 3 rows are dropped. The score line
 * is drawn with the engine font in screen coordinates, so the crop does not
 * cut the digits.
 *
 * Speed: the panel runs at 25.5 Hz (or 32 Hz), so instead of the Arduino's
 * 26 -> 55 FPS ramp, the game runs 1 .. ~2 game cycles per panel frame at the
 * same ramp; one frame is rendered however many cycles ran.
 */
#include "clock_port_gl.h"
#include "clock_port_games_config.h"

#if GAME_ENABLE_DINO


#ifndef PROGMEM
#define PROGMEM
#endif

#include "assets/trex-up-1.h"
#include "assets/trex-up-2.h"
#include "assets/trex-up-3.h"
#include "assets/trex-duck-1.h"
#include "assets/trex-duck-2.h"
#include "assets/trex-dead-1-no-outline.h"
#include "assets/trex-dead-2-no-outline.h"
#include "assets/ground-1.h"
#include "assets/ground-2.h"
#include "assets/ground-3.h"
#include "assets/ground-4.h"
#include "assets/ground-5.h"
#include "assets/cacti-big-big.h"
#include "assets/cacti-big-small.h"
#include "assets/cacti-small-big.h"
#include "assets/cacti-small-small-small.h"
#include "assets/pterodactyl-1.h"
#include "assets/pterodactyl-2.h"
#include "assets/splash-screen.h"
#include "assets/game-over.h"
#include "assets/restart-icon.h"
#include "assets/hearts-5x.h"

/* ---- Balance constants (unchanged from t-rex-duino) ------------------------ */
#define PLAYER_SAFE_ZONE_WIDTH            28
#define CACTI_RESPAWN_RATE                42
#define GROUND_CACTI_SCROLL_SPEED          4
#define PTERODACTY_SPEED                   6
#define PTERODACTY_RESPAWN_RATE          220
#define INCREASE_FPS_EVERY_N_SCORE_POINTS 192
#define LIVES_START                        1
#define LIVES_MAX                          1
#define SPAWN_NEW_LIVE_MIN_CYCLES        800
#define TARGET_FPS_START                  26
#define TARGET_FPS_MAX                    55

#define T_REX_JUMP_MOMENTUM                8
#define T_REX_JUMP_MOMENTUM_DUCKED         6
#define PTERODACTYL_POSITION_Y1           15
#define PTERODACTYL_POSITION_Y2           25
#define PTERODACTYL_POSITION_Y3           35
#define CACTUS_POSITION_Y                 61
#define GROUND_POSITION_Y                 64
#define HEART_MIN_Y                       15
#define HEART_DY                          35

#define DW   128          /* game canvas */
#define DH    64
#define CROP_TOP   3      /* canvas rows 3..63 -> screen rows 0..121 */
#define SHOW_COLS  125    /* canvas columns 0..124 -> screen columns 0..249 */

/* ---- Bitmap / sprite types (engine.h) -------------------------------------- */
typedef struct {
  uint8_t w, h;
  const uint8_t *data;
  const uint8_t *mask;      /* may be NULL */
} dbm_t;

typedef struct {
  const dbm_t *bm;
  int8_t x, y;
  bool anchor_bl;           /* y is the bottom edge */
  uint8_t limit_w;
} dspr_t;

enum {
  BM_TREX_UP1, BM_TREX_UP2, BM_TREX_UP3, BM_TREX_DUCK1, BM_TREX_DUCK2, BM_TREX_DEAD1, BM_TREX_DEAD2,
  BM_GROUND1, BM_GROUND2, BM_GROUND3, BM_GROUND4, BM_GROUND5,
  BM_CACTI_2B, BM_CACTI_BS, BM_CACTI_SB, BM_CACTI_3S,
  BM_PTERO1, BM_PTERO2, BM_SPLASH, BM_GAMEOVER, BM_RESTART, BM_HEARTS,
  BM_COUNT
};
static dbm_t s_bm[BM_COUNT];
static bool s_bm_ready;

static dbm_t make_bm(const uint8_t *bitmap, const uint8_t *mask)
{
  dbm_t b;
  b.w = bitmap[0];
  b.h = bitmap[1];
  b.data = bitmap + 2;
  b.mask = (mask != NULL) ? (mask + 2) : NULL;
  return b;
}

static void bm_init(void)
{
  if (s_bm_ready) {
    return;
  }
  s_bm[BM_TREX_UP1]  = make_bm(trex_up_1s_bitmap, trex_up_1s_mask);
  s_bm[BM_TREX_UP2]  = make_bm(trex_up_2s_bitmap, trex_up_2s_mask);
  s_bm[BM_TREX_UP3]  = make_bm(trex_up_3s_bitmap, trex_up_3s_mask);
  s_bm[BM_TREX_DUCK1] = make_bm(trex_duck_1s_bitmap, trex_duck_1s_mask);
  s_bm[BM_TREX_DUCK2] = make_bm(trex_duck_2s_bitmap, trex_duck_2s_mask);
  s_bm[BM_TREX_DEAD1] = make_bm(trex_dead_1s_no_outline_bitmap, trex_dead_1s_no_outline_mask);
  s_bm[BM_TREX_DEAD2] = make_bm(trex_dead_2s_no_outline_bitmap, trex_dead_2s_no_outline_mask);
  s_bm[BM_GROUND1] = make_bm(ground_1_bitmap, NULL);
  s_bm[BM_GROUND2] = make_bm(ground_2_bitmap, NULL);
  s_bm[BM_GROUND3] = make_bm(ground_3_bitmap, NULL);
  s_bm[BM_GROUND4] = make_bm(ground_4_bitmap, NULL);
  s_bm[BM_GROUND5] = make_bm(ground_5_bitmap, NULL);
  s_bm[BM_CACTI_2B] = make_bm(cacti_big_big_bitmap, cacti_big_big_mask);
  s_bm[BM_CACTI_BS] = make_bm(cacti_big_small_bitmap, cacti_big_small_mask);
  s_bm[BM_CACTI_SB] = make_bm(cacti_small_big_bitmap, cacti_small_big_mask);
  s_bm[BM_CACTI_3S] = make_bm(cacti_small_small_small_bitmap, cacti_small_small_small_mask);
  s_bm[BM_PTERO1] = make_bm(pterodactyl_1_bitmap, pterodactyl_1_mask);
  s_bm[BM_PTERO2] = make_bm(pterodactyl_2_bitmap, pterodactyl_2_mask);
  s_bm[BM_SPLASH] = make_bm(splash_screen_bitmap, NULL);
  s_bm[BM_GAMEOVER] = make_bm(game_over_bitmap, game_over_mask);
  s_bm[BM_RESTART] = make_bm(restart_icon_bitmap, restart_icon_mask);
  s_bm[BM_HEARTS] = make_bm(hearts_5x_bitmap, NULL);
  s_bm_ready = true;
}

/* ---- Page-format canvas (engine.h: BitCanvas) ------------------------------- */
static uint8_t s_canvas[DW * DH / 8];
static uint16_t s_dup[256];                 /* 8 bits -> the same bits doubled (16 bits) */

static void canvas_clear(void)
{
  memset(s_canvas, 0, sizeof(s_canvas));
}

static int16_t imin16(int16_t a, int16_t b) { return (a < b) ? a : b; }
static int16_t imax16(int16_t a, int16_t b) { return (a > b) ? a : b; }

static void canvas_render(const dspr_t *sp)
{
  if (sp->bm == NULL) {
    return;
  }
  const dbm_t *bm = sp->bm;
  const int16_t sX0 = sp->x;
  const int16_t sX1 = sX0 + ((bm->w < sp->limit_w) ? bm->w : sp->limit_w);
  const int16_t sY0 = (int16_t)sp->y - (sp->anchor_bl ? bm->h : 0);
  const int16_t sY1 = sY0 + bm->h;
  if ((sX0 >= DW) || (sX1 <= 0) || (sY0 >= DH) || (sY1 <= 0)) {
    return;
  }
  const uint8_t Xto = (uint8_t)imin16(sX1, DW);
  const uint8_t Yto = (uint8_t)imin16(sY1, DH);
  const uint8_t bit_offset = (uint8_t)((sY0 % 8) + (((sY0 % 8) < 0) ? 8 : 0));
  const uint8_t bm_byte_h = (uint8_t)((bm->h + 7) / 8);

  for (uint8_t y = (uint8_t)imax16(sY0, 0); y < (8 * ((Yto + 7) / 8)); y = (uint8_t)(y + 8)) {
    const uint8_t y_byte = (uint8_t)(y / 8);
    const uint8_t sy = (uint8_t)(y - sY0);
    const uint8_t sy_byte = (uint8_t)((sy + 7) / 8);
    uint8_t *row = s_canvas + (y_byte * DW);

    const uint8_t *mask_cur = (bm->mask && (sy_byte < bm_byte_h)) ? (bm->mask + (sy_byte * bm->w)) : NULL;
    const uint8_t *mask_prev = (bm->mask && sy_byte && ((sy_byte - 1) < bm_byte_h)) ? (bm->mask + ((sy_byte - 1) * bm->w)) : NULL;
    const uint8_t *data_cur = (sy_byte < bm_byte_h) ? (bm->data + (sy_byte * bm->w)) : NULL;
    const uint8_t *data_prev = (sy_byte && ((sy_byte - 1) < bm_byte_h)) ? (bm->data + ((sy_byte - 1) * bm->w)) : NULL;

    for (uint8_t x = (uint8_t)imax16(sX0, 0); x < Xto; ++x) {
      const uint8_t sx = (uint8_t)(x - sX0);
      uint8_t cb = row[x];
      if (mask_prev != NULL) { cb &= (uint8_t)~(mask_prev[sx] >> (8 - bit_offset)); }
      if (mask_cur != NULL)  { cb &= (uint8_t)~(mask_cur[sx] << bit_offset); }
      if (data_prev != NULL) { cb |= (uint8_t)(data_prev[sx] >> (8 - bit_offset)); }
      if (data_cur != NULL)  { cb |= (uint8_t)(data_cur[sx] << bit_offset); }
      row[x] = cb;
    }
  }
}

/* Pixel-perfect test of s2 against s1's bitmap (engine.h: CollisionDetector). */
static bool collide(const dspr_t *s1, const dspr_t *s2)
{
  if ((s1->bm == NULL) || (s2->bm == NULL)) {
    return false;
  }
  const uint8_t width = s1->bm->w;
  const uint8_t height = s1->bm->h;
  const int16_t sX0 = (int16_t)s2->x - s1->x;
  const int16_t sX1 = sX0 + ((s2->bm->w < s2->limit_w) ? s2->bm->w : s2->limit_w);
  const int16_t sY0 = (int16_t)s2->y - (s2->anchor_bl ? s2->bm->h : 0) - s1->y + (s1->anchor_bl ? s1->bm->h : 0);
  const int16_t sY1 = sY0 + s2->bm->h;
  if ((sX0 >= width) || (sX1 <= 0) || (sY0 >= height) || (sY1 <= 0)) {
    return false;
  }
  const uint8_t Xto = (uint8_t)imin16(sX1, width);
  const uint8_t Yto = (uint8_t)imin16(sY1, height);
  for (uint8_t y = (uint8_t)imax16(sY0, 0); y < Yto; ++y) {
    const uint8_t y_byte = (uint8_t)(y / 8);
    const uint8_t y_bit = (uint8_t)(y % 8);
    const uint8_t sy = (uint8_t)(y - sY0);
    const uint8_t sy_byte = (uint8_t)(sy / 8);
    const uint8_t sy_bit = (uint8_t)(sy % 8);
    const uint8_t *d1 = s1->bm->data + (y_byte * width);
    const uint8_t *d2 = s2->bm->data + (sy_byte * s2->bm->w);
    for (uint8_t x = (uint8_t)imax16(sX0, 0); x < Xto; ++x) {
      const uint8_t sx = (uint8_t)(x - sX0);
      if (((d1[x] & (1U << y_bit)) != 0U) && ((d2[sx] & (1U << sy_bit)) != 0U)) {
        return true;
      }
    }
  }
  return false;
}

/* ---- Game objects ------------------------------------------------------------ */
static bool sc_active(const dspr_t *s)
{
  return s->x > -(int8_t)s->bm->w;
}

static void sc_scroll(dspr_t *s, uint8_t speed)
{
  for (uint8_t i = 0U; sc_active(s) && (i < speed); ++i) {
    --s->x;
  }
}

static uint8_t scale_value(uint8_t val, uint8_t limit)
{
  return (uint8_t)(((uint16_t)val * limit) >> 8);
}

/* SpawnHold: only one obstacle at a time may count down to a spawn */
static const void *s_hold_owner;
static uint8_t s_hold_counter;

static bool hold_try_acquire(const void *me, uint8_t count_before_spawn)
{
  if (s_hold_owner == NULL) {
    s_hold_counter = count_before_spawn;
    s_hold_owner = me;
    return false;
  }
  if (s_hold_owner == me) {
    if (s_hold_counter != 0U) {
      --s_hold_counter;
      return false;
    }
    s_hold_owner = NULL;
    return true;
  }
  return false;
}

static uint16_t drand(void)
{
  return (uint16_t)gl_rand();
}

/* T-Rex */
typedef enum { TX_UP = 0, TX_DUCK, TX_DEAD } trex_state_t;
static dspr_t s_trex;
static trex_state_t s_tx_state;
static int8_t s_dy, s_vy;
static bool s_skip_step;
static uint8_t s_bitmap_id, s_blink_cnt;

static bool trex_jumping(void) { return (s_dy != 0) || (s_vy != 0); }
static bool trex_blinking(void) { return s_blink_cnt != 0U; }

static void trex_reset(void)
{
  s_trex.bm = &s_bm[BM_TREX_UP1];
  s_trex.x = 5;
  s_trex.y = 60;
  s_trex.anchor_bl = true;
  s_trex.limit_w = 0xFF;
  s_tx_state = TX_UP;
  s_dy = 0;
  s_vy = 0;
  s_skip_step = false;
  s_bitmap_id = 0U;
  s_blink_cnt = 0U;
}

static void trex_jump(void)
{
  if (trex_jumping() || (s_tx_state == TX_DEAD)) {
    return;
  }
  s_vy = (s_tx_state == TX_UP) ? T_REX_JUMP_MOMENTUM : T_REX_JUMP_MOMENTUM_DUCKED;
}

static void trex_duck(bool to_duck)
{
  if (to_duck) {
    if ((s_tx_state == TX_UP) && !trex_jumping()) {
      s_tx_state = TX_DUCK;
    }
  } else if (s_tx_state == TX_DUCK) {
    s_tx_state = TX_UP;
  }
}

static void trex_die(void)
{
  s_trex.bm = &s_bm[(s_tx_state == TX_DUCK) ? BM_TREX_DEAD2 : BM_TREX_DEAD1];
  s_tx_state = TX_DEAD;
  s_vy = 0;
}

static void trex_animation(void)
{
  if (s_blink_cnt != 0U) {
    --s_blink_cnt;
  }
  if ((s_blink_cnt & 1U) != 0U) {
    s_trex.bm = NULL;
    return;
  }
  uint8_t start = 0U;
  uint8_t end = 0U;
  if (s_tx_state == TX_UP) {
    start = 0U;
    end = trex_jumping() ? 0U : 3U;
  } else if (s_tx_state == TX_DUCK) {
    start = 3U;
    end = trex_jumping() ? 3U : 5U;
  } else {
    start = 5U;
    end = 5U;
  }
  if (!((s_bitmap_id >= start) && (s_bitmap_id < end))) {
    s_bitmap_id = start;
  }
  if ((s_bitmap_id + 1U) < end) {
    ++s_bitmap_id;
  } else {
    s_bitmap_id = start;
  }
  s_trex.bm = &s_bm[BM_TREX_UP1 + s_bitmap_id];
}

static void trex_motion(void)
{
  int8_t avy = (s_vy < 0) ? (int8_t)-s_vy : s_vy;
  if ((avy <= 1) && !s_skip_step) {          /* prolongs the top of the jump */
    s_skip_step = true;
    return;
  }
  s_skip_step = false;
  s_dy = (int8_t)(s_dy + s_vy);
  s_trex.y = (int8_t)(s_trex.y - s_vy);
  if (s_dy != 0) {
    --s_vy;
  } else {
    s_vy = 0;
  }
}

static void trex_step(void)
{
  trex_animation();
  trex_motion();
}

/* Ground (three tiles, endless) */
static dspr_t s_ground[3];

static void ground_reset(void)
{
  static const int8_t k_start[3] = {-1, 63, 127};
  for (int i = 0; i < 3; ++i) {
    s_ground[i].bm = &s_bm[BM_GROUND1];
    s_ground[i].x = k_start[i];
    s_ground[i].y = GROUND_POSITION_Y;
    s_ground[i].anchor_bl = true;
    s_ground[i].limit_w = 0xFF;
  }
}

static void ground_step(dspr_t *g)
{
  for (uint8_t i = 0U; i < GROUND_CACTI_SCROLL_SPEED; ++i) {
    --g->x;
    if (!sc_active(g)) {
      static const uint8_t k_pick[8] = {BM_GROUND1, BM_GROUND2, BM_GROUND3, BM_GROUND4, BM_GROUND5, BM_GROUND1, BM_GROUND2, BM_GROUND3};
      g->bm = &s_bm[k_pick[drand() & 7U]];
      g->x = 127;
    }
  }
}

/* Cacti */
typedef struct { dspr_t s; uint8_t respawn_wait; } cactus_t;
static cactus_t s_cactus[2];

static void cactus_reset(cactus_t *c)
{
  c->s.bm = &s_bm[BM_CACTI_SB];
  c->s.x = -127;
  c->s.y = CACTUS_POSITION_Y;
  c->s.anchor_bl = true;
  c->s.limit_w = 0xFF;
  c->respawn_wait = 0U;
}

static void cactus_step(cactus_t *c)
{
  sc_scroll(&c->s, GROUND_CACTI_SCROLL_SPEED);
  if (!sc_active(&c->s)) {
    if (c->respawn_wait != 0U) {
      --c->respawn_wait;
      return;
    }
    if (!hold_try_acquire(c, PLAYER_SAFE_ZONE_WIDTH)) {
      return;
    }
    static const uint8_t k_pick[8] = {BM_CACTI_SB, BM_CACTI_SB, BM_CACTI_BS, BM_CACTI_BS, BM_CACTI_2B, BM_CACTI_2B, BM_CACTI_3S, BM_CACTI_3S};
    const uint16_t r = drand();
    const uint8_t i = (uint8_t)(r & 7U);
    c->s.bm = &s_bm[k_pick[i]];
    /* even picks show a fixed number of cacti, odd picks the whole bitmap */
    static const uint8_t k_fixed[4] = {10, 14, 14, 18};
    c->s.limit_w = ((i & 1U) == 0U) ? k_fixed[i >> 1] : c->s.bm->w;
    c->respawn_wait = scale_value((uint8_t)r, CACTI_RESPAWN_RATE);
    c->s.x = 127;
  }
}

/* Pterodactyl */
typedef struct { dspr_t s; uint8_t respawn_wait, anim_skip; } ptero_t;
static ptero_t s_ptero;

static void ptero_reset(void)
{
  s_ptero.s.bm = &s_bm[BM_PTERO1];
  s_ptero.s.x = -127;
  s_ptero.s.y = PTERODACTYL_POSITION_Y1;
  s_ptero.s.anchor_bl = false;
  s_ptero.s.limit_w = 0xFF;
  s_ptero.respawn_wait = 0U;
  s_ptero.anim_skip = 0U;
}

static void ptero_step(void)
{
  sc_scroll(&s_ptero.s, PTERODACTY_SPEED);
  if (s_ptero.anim_skip != 0U) {
    --s_ptero.anim_skip;
  } else {
    s_ptero.anim_skip = 6U;
    s_ptero.s.bm = (s_ptero.s.bm == &s_bm[BM_PTERO1]) ? &s_bm[BM_PTERO2] : &s_bm[BM_PTERO1];
  }
  if (!sc_active(&s_ptero.s)) {
    if (s_ptero.respawn_wait != 0U) {
      --s_ptero.respawn_wait;
      return;
    }
    if (!hold_try_acquire(&s_ptero, PLAYER_SAFE_ZONE_WIDTH * 2)) {
      return;
    }
    static const int8_t k_y[4] = {PTERODACTYL_POSITION_Y1, PTERODACTYL_POSITION_Y2, PTERODACTYL_POSITION_Y2, PTERODACTYL_POSITION_Y3};
    const uint16_t r = drand();
    s_ptero.s.y = k_y[r & 3U];
    s_ptero.respawn_wait = (uint8_t)(scale_value((uint8_t)r, PTERODACTY_RESPAWN_RATE / 2) + (PTERODACTY_RESPAWN_RATE / 2));
    s_ptero.s.x = 127;
  }
}

/* Extra life */
static dspr_t s_heart;
static uint16_t s_heart_wait;

static void heart_reset(void)
{
  s_heart.bm = &s_bm[BM_HEARTS];
  s_heart.x = -127;
  s_heart.y = HEART_MIN_Y;
  s_heart.anchor_bl = false;
  s_heart.limit_w = 7;
  s_heart_wait = SPAWN_NEW_LIVE_MIN_CYCLES;
}

static void heart_step(void)
{
  sc_scroll(&s_heart, GROUND_CACTI_SCROLL_SPEED);
  if (!sc_active(&s_heart)) {
    if (s_heart_wait != 0U) {
      --s_heart_wait;
      return;
    }
    const uint16_t r = drand();
    s_heart_wait = (uint16_t)(SPAWN_NEW_LIVE_MIN_CYCLES + (r & 0xFFU));
    s_heart.y = (int8_t)(HEART_MIN_Y + scale_value((uint8_t)(r >> 6), HEART_DY));
    s_heart.x = 127;
  }
}

/* ---- Round state --------------------------------------------------------------- */
typedef enum { DS_SPLASH = 0, DS_PLAY, DS_OVER } dino_state_t;

static dino_state_t s_state;
static uint16_t s_score, s_hi;
static uint8_t s_fps, s_lives;
static bool s_game_over;
static float s_cycle_acc;
static int s_over_timer;
static dspr_t s_hearts_hud;

static void round_reset(void)
{
  s_hold_owner = NULL;
  s_hold_counter = 0U;
  trex_reset();
  ground_reset();
  cactus_reset(&s_cactus[0]);
  cactus_reset(&s_cactus[1]);
  ptero_reset();
  heart_reset();
  s_score = 0U;
  s_fps = TARGET_FPS_START;
  s_lives = LIVES_START;
  s_game_over = false;
  s_cycle_acc = 0.0f;
  s_hearts_hud.bm = &s_bm[BM_HEARTS];
  s_hearts_hud.x = 50;
  s_hearts_hud.y = 5;
  s_hearts_hud.anchor_bl = false;
  s_hearts_hud.limit_w = (uint8_t)(6U * s_lives + 1U);
}

/* One game cycle (the body of the original loop after rendering). */
static void game_cycle(bool jump, bool duck)
{
  if (!trex_blinking() &&
      (collide(&s_trex, &s_cactus[0].s) || collide(&s_trex, &s_cactus[1].s) || collide(&s_trex, &s_ptero.s))) {
    if (s_lives != 0U) {
      s_blink_cnt = PLAYER_SAFE_ZONE_WIDTH;
      --s_lives;
    } else {
      trex_die();
      s_game_over = true;
      return;
    }
  }
  if ((s_lives < LIVES_MAX) && collide(&s_trex, &s_heart)) {
    ++s_lives;
    s_heart.x = (int8_t)-(int8_t)s_heart.bm->w;
  }
  if (jump) {
    trex_jump();
  }
  trex_duck(duck);

  ground_step(&s_ground[0]);
  ground_step(&s_ground[1]);
  ground_step(&s_ground[2]);
  cactus_step(&s_cactus[0]);
  cactus_step(&s_cactus[1]);
  ptero_step();
  heart_step();
  trex_step();

  if (s_score < 0xFFFEU) {
    ++s_score;
  }
  if (((s_score % INCREASE_FPS_EVERY_N_SCORE_POINTS) == 0U) && (s_fps < TARGET_FPS_MAX)) {
    ++s_fps;
  }
  s_hearts_hud.limit_w = (uint8_t)(6U * s_lives + 1U);
}

/* ---- Rendering ------------------------------------------------------------------- */
/* Canvas (128 x 64, page format) -> shadow buffer at 2x, cropped to 250 x 122. */
static void blit_canvas_2x(void)
{
  for (int src_y = CROP_TOP; src_y < DH; ++src_y) {
    const uint8_t *page = s_canvas + ((src_y >> 3) * DW);
    const uint8_t bit = (uint8_t)(src_y & 7);
    uint8_t row[16];
    memset(row, 0, sizeof(row));
    for (int x = 0; x < SHOW_COLS; ++x) {
      if (((page[x] >> bit) & 1U) != 0U) {
        row[x >> 3] |= (uint8_t)(0x80U >> (x & 7));
      }
    }
    uint8_t *dst = gl_row_ptr((src_y - CROP_TOP) * 2);
    for (int i = 0; i < 16; ++i) {
      uint16_t d = s_dup[row[i]];
      dst[2 * i] = (uint8_t)(d >> 8);
      dst[(2 * i) + 1] = (uint8_t)(d & 0xFFU);
    }
    memcpy(gl_row_ptr(((src_y - CROP_TOP) * 2) + 1), dst, 32U);
  }
}

static void draw_hud(void)
{
  char text[24];
  snprintf(text, sizeof(text), "HI %05u  %05u", (unsigned)s_hi, (unsigned)s_score);
  gl_text(122, 2, text, 1, GL_SET);
}

static void render_game(void)
{
  canvas_clear();
  canvas_render(&s_hearts_hud);
  canvas_render(&s_ground[0]);
  canvas_render(&s_ground[1]);
  canvas_render(&s_ground[2]);
  canvas_render(&s_cactus[0].s);
  canvas_render(&s_cactus[1].s);
  canvas_render(&s_ptero.s);
  canvas_render(&s_heart);
  canvas_render(&s_trex);
  if (s_game_over) {
    dspr_t over = { &s_bm[BM_GAMEOVER], 15, 12, false, 0xFF };
    dspr_t restart = { &s_bm[BM_RESTART], 55, 25, false, 0xFF };
    canvas_render(&over);
    canvas_render(&restart);
  }
  blit_canvas_2x();
  draw_hud();
}

static void render_splash(void)
{
  canvas_clear();
  dspr_t splash = { &s_bm[BM_SPLASH], 0, 0, false, 0xFF };
  canvas_render(&splash);
  blit_canvas_2x();
  char text[16];
  snprintf(text, sizeof(text), "HI %05u", (unsigned)s_hi);
  gl_text_box(gl_w - gl_text_w(text, 1) - 10, 4, text, 1);
}

/* ---- Entry points ---------------------------------------------------------------------- */
static void dino_start(void)
{
  bm_init();
  for (int v = 0; v < 256; ++v) {
    uint16_t d = 0U;
    for (int b = 0; b < 8; ++b) {
      if ((v & (1 << b)) != 0) {
        d = (uint16_t)(d | (3U << (2 * b)));
      }
    }
    s_dup[v] = d;
  }
  round_reset();
  s_state = DS_SPLASH;
  render_splash();
}

static void finish_round(void)
{
  s_state = DS_OVER;
  s_over_timer = 0;
  if (s_score > s_hi) {
    s_hi = s_score;
  }
}

static void dino_frame(const gl_input_t *in)
{
  switch (s_state) {
    case DS_SPLASH:
      if (GL_PRESS(in)) {
        round_reset();
        s_state = DS_PLAY;
      } else {
        gl_idle();
      }
      break;

    case DS_PLAY: {
      bool jump = GL_ACT(in);
      bool duck = in->left || in->right;
      s_cycle_acc += (float)s_fps / GL_FPS;
      int cycles = (int)s_cycle_acc;
      s_cycle_acc -= (float)cycles;
      for (int i = 0; (i < cycles) && !s_game_over; ++i) {
        game_cycle(jump, duck);
      }
      if (s_game_over) {
        finish_round();
      }
      render_game();
      break;
    }

    case DS_OVER:
    default:
      render_game();
      if (GL_CLICK(in) && (++s_over_timer > GL_FRAMES(500))) {
        round_reset();
        s_state = DS_PLAY;
      } else {
        gl_idle();
      }
      break;
  }
}

const gl_game_t game_dino = { "DINO", GL_LANDSCAPE, dino_start, dino_frame };

#endif /* GAME_ENABLE_DINO */
