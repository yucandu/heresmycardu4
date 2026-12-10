/*
 * game_copter.c - side-scrolling helicopter (landscape, no need to turn the clock)
 *
 * Any of the three inputs (either wheel direction or the push button) is
 * "thrust". The cave lives in the background layer: every frame it is
 * scrolled left by a few pixels and only the new columns on the right are
 * drawn, so the cost per frame is one shift plus a few columns, however
 * detailed the dithered walls are. Copter, obstacles, smoke and the HUD are
 * drawn on top of a copy of that layer.
 */
#include "clock_port_gl.h"
#include "clock_port_games_config.h"

#if GAME_ENABLE_COPTER


#define CAVE_W          250
#define CAVE_H          122
#define COPTER_X        46
#define COPTER_W        16
#define COPTER_H        9
#define MAX_OBS         3
#define MAX_PUFF        6

typedef enum { CS_TITLE = 0, CS_PLAY, CS_CRASH, CS_OVER } copter_state_t;

typedef struct { int x, y, w, h; bool on; } obstacle_t;
typedef struct { int x, y, age; } puff_t;

static copter_state_t s_state;
static uint8_t s_top[CAVE_W];
static uint8_t s_bot[CAVE_W];
static int s_world_x;
static float s_cave_c, s_slope;
static int s_slope_left, s_gap;
static float s_cy, s_vy, s_scroll_acc;
static int s_dist, s_best, s_next_obs, s_timer;
static obstacle_t s_obs[MAX_OBS];
static puff_t s_puff[MAX_PUFF];
static int s_puff_next;

static const char *const k_copter_a[COPTER_H] = {
  "....XXXXXXXXXX..", ".......X........", "....XXXXXXX.....", "XX.XXXXXXXXXX...",
  "XXXXXXXXooXXXX..", "XX.XXXXXXXXXXX..", "...XXXXXXXXXX...", "....X.....X.....", "...XXXXXXXXXX..."
};
static const char *const k_copter_b[COPTER_H] = {
  ".......XXX......", ".......X........", "....XXXXXXX.....", "XX.XXXXXXXXXX...",
  "XXXXXXXXooXXXX..", "XX.XXXXXXXXXXX..", "...XXXXXXXXXX...", "....X.....X.....", "...XXXXXXXXXX..."
};

/* ---- Cave ---------------------------------------------------------------- */
static void cave_next(int *top, int *bot)
{
  if (--s_slope_left <= 0) {
    s_slope = ((float)gl_rand_n(7) - 3.0f) * 0.35f;
    s_slope_left = gl_rand_range(8, 28);
  }
  s_cave_c += s_slope;
  float lo = 5.0f + ((float)s_gap * 0.5f);
  float hi = 116.0f - ((float)s_gap * 0.5f);
  if (s_cave_c < lo) { s_cave_c = lo; s_slope = (s_slope < 0.0f) ? -s_slope : s_slope; }
  if (s_cave_c > hi) { s_cave_c = hi; s_slope = (s_slope > 0.0f) ? -s_slope : s_slope; }
  *top = (int)(s_cave_c - ((float)s_gap * 0.5f));
  *bot = (int)(s_cave_c + ((float)s_gap * 0.5f));
}

static void draw_column(int sx, int wx, int top, int bot)
{
  gl_vfill_phase(sx, 0, top, gl_gray(7), wx);                 /* ceiling: 44 % gray   */
  gl_vline(sx, top - 2, 2, GL_SET);                           /* solid edge           */
  gl_vfill_phase(sx, top, bot - top, gl_gray(1), wx);         /* faint dotted air     */
  gl_vline(sx, bot, 2, GL_SET);
  gl_vfill_phase(sx, bot + 2, CAVE_H - bot - 2, gl_gray(10), wx);   /* floor: 62 % gray */
}

static int current_gap(void)
{
  int gap = 84 - (s_dist / 60);
  return (gap < 52) ? 52 : gap;
}

static void cave_push_columns(int n)
{
  memmove(s_top, s_top + n, (size_t)(CAVE_W - n));
  memmove(s_bot, s_bot + n, (size_t)(CAVE_W - n));
  gl_draw_to_bg(true);
  gl_bg_scroll_left(n);
  for (int i = 0; i < n; ++i) {
    ++s_world_x;
    s_gap += (current_gap() > s_gap) ? 1 : ((current_gap() < s_gap) ? -1 : 0);
    int top;
    int bot;
    cave_next(&top, &bot);
    int x = CAVE_W - n + i;
    s_top[x] = (uint8_t)top;
    s_bot[x] = (uint8_t)bot;
    draw_column(x, s_world_x, top, bot);
  }
  gl_draw_to_bg(false);
}

static void cave_init(void)
{
  s_gap = 96;
  s_cave_c = 61.0f;
  s_slope = 0.0f;
  s_slope_left = 60;
  s_world_x = 0;
  gl_draw_to_bg(true);
  gl_clear();
  for (int x = 0; x < CAVE_W; ++x) {
    ++s_world_x;
    int top;
    int bot;
    if (x < 90) {
      top = 61 - (s_gap / 2);
      bot = 61 + (s_gap / 2);
    } else {
      s_gap += (s_gap > 84) ? -1 : 0;
      cave_next(&top, &bot);
    }
    s_top[x] = (uint8_t)top;
    s_bot[x] = (uint8_t)bot;
    draw_column(x, s_world_x, top, bot);
  }
  gl_draw_to_bg(false);
}

/* ---- Game ---------------------------------------------------------------- */
static void game_reset(void)
{
  cave_init();
  s_cy = 56.0f;
  s_vy = 0.0f;
  s_scroll_acc = 0.0f;
  s_dist = 0;
  s_next_obs = 260;
  s_timer = 0;
  s_puff_next = 0;
  memset(s_obs, 0, sizeof(s_obs));
  memset(s_puff, 0, sizeof(s_puff));
  for (int i = 0; i < MAX_PUFF; ++i) {
    s_puff[i].age = 99;
  }
}

static void draw_scene(bool rotor_a)
{
  gl_restore_bg();
  for (int i = 0; i < MAX_OBS; ++i) {
    if (s_obs[i].on) {
      gl_fill(s_obs[i].x, s_obs[i].y, s_obs[i].w, s_obs[i].h, gl_gray(11));
      gl_rect(s_obs[i].x, s_obs[i].y, s_obs[i].w, s_obs[i].h, GL_SET);
    }
  }
  for (int i = 0; i < MAX_PUFF; ++i) {
    if (s_puff[i].age < 10) {
      int r = 1 + (s_puff[i].age / 4);
      gl_circle(s_puff[i].x, s_puff[i].y, r, GL_SET);
    }
  }
  int cy = (int)s_cy;
  gl_fill(COPTER_X, cy, COPTER_W, COPTER_H, gl_pat_white);
  gl_sprite(COPTER_X, cy, rotor_a ? k_copter_a : k_copter_b, COPTER_H);
}

static void draw_hud(void)
{
  char text[16];
  snprintf(text, sizeof(text), "%d", s_dist / 10);
  gl_text_box(2, 2, text, 1);
}

static bool hits_world(void)
{
  int cy = (int)s_cy;
  for (int x = COPTER_X + 2; x < (COPTER_X + COPTER_W - 1); ++x) {
    if (((cy + 1) < (int)s_top[x]) || ((cy + COPTER_H - 1) >= (int)s_bot[x])) {
      return true;
    }
  }
  for (int i = 0; i < MAX_OBS; ++i) {
    if (s_obs[i].on &&
        ((COPTER_X + COPTER_W - 2) > s_obs[i].x) && ((COPTER_X + 2) < (s_obs[i].x + s_obs[i].w)) &&
        ((cy + COPTER_H - 1) > s_obs[i].y) && ((cy + 1) < (s_obs[i].y + s_obs[i].h))) {
      return true;
    }
  }
  return false;
}

static void spawn_obstacle(void)
{
  for (int i = 0; i < MAX_OBS; ++i) {
    if (!s_obs[i].on) {
      int top = s_top[CAVE_W - 1];
      int bot = s_bot[CAVE_W - 1];
      s_obs[i].w = gl_rand_range(7, 11);
      s_obs[i].h = gl_rand_range(16, 24);
      int room = (bot - top) - s_obs[i].h - 16;
      s_obs[i].y = top + 8 + ((room > 0) ? gl_rand_n(room) : 0);
      s_obs[i].x = CAVE_W;
      s_obs[i].on = true;
      return;
    }
  }
}

static void copter_start(void)
{
  game_reset();
  s_state = CS_TITLE;
  draw_scene(true);
  draw_hud();
  gl_text_box((gl_w - 76) / 2, 14, "COPTER", 2);
  gl_text_box((gl_w - gl_text_w("CLICK TO FLY", 1) - 6) / 2, 100, "CLICK TO FLY", 1);
}

static void play_frame(const gl_input_t *in)
{
  gl_exit_block();
  bool thrust = in->left || in->right || GL_ACT(in);
  s_vy += (thrust ? -340.0f : 250.0f) * GL_DT;
  if (s_vy < -125.0f) { s_vy = -125.0f; }
  if (s_vy > 150.0f)  { s_vy = 150.0f; }
  s_cy += s_vy * GL_DT;

  float speed = 70.0f + (float)(s_dist / 45);
  if (speed > 135.0f) {
    speed = 135.0f;
  }
  s_scroll_acc += speed * GL_DT;
  int n = (int)s_scroll_acc;
  s_scroll_acc -= (float)n;
  if (n > 0) {
    cave_push_columns(n);
    s_dist += n;
    for (int i = 0; i < MAX_OBS; ++i) {
      if (s_obs[i].on) {
        s_obs[i].x -= n;
        if ((s_obs[i].x + s_obs[i].w) < 0) {
          s_obs[i].on = false;
        }
      }
    }
    for (int i = 0; i < MAX_PUFF; ++i) {
      s_puff[i].x -= n;
    }
    if (s_dist >= s_next_obs) {
      spawn_obstacle();
      s_next_obs = s_dist + gl_rand_range(150, 260);
    }
  }
  if ((gl_frames & 1U) == 0U) {
    puff_t *p = &s_puff[s_puff_next];
    s_puff_next = (s_puff_next + 1) % MAX_PUFF;
    p->x = COPTER_X - 1;
    p->y = (int)s_cy + 5;
    p->age = 0;
  }
  for (int i = 0; i < MAX_PUFF; ++i) {
    ++s_puff[i].age;
  }

  draw_scene((gl_frames & 1U) != 0U);
  draw_hud();
  if (((int)s_cy < 0) || (((int)s_cy + COPTER_H) > CAVE_H) || hits_world()) {
    s_state = CS_CRASH;
    s_timer = 0;
    if ((s_dist / 10) > s_best) {
      s_best = s_dist / 10;
    }
  }
}

static void copter_frame(const gl_input_t *in)
{
  switch (s_state) {
    case CS_TITLE:
      if (GL_PRESS(in)) {
        s_state = CS_PLAY;
      } else {
        gl_idle();
      }
      break;
    case CS_PLAY:
      play_frame(in);
      break;
    case CS_CRASH: {
      int r = 3 + (s_timer * 2);
      int cx = COPTER_X + (COPTER_W / 2);
      int cy = (int)s_cy + (COPTER_H / 2);
      gl_circle(cx, cy, r, GL_SET);
      if (s_timer > 2) {
        gl_circle(cx, cy, r - 5, GL_SET);
      }
      if (++s_timer > 9) {
        char text[40];
        gl_text_box((gl_w - 110) / 2, 18, "GAME OVER", 2);
        snprintf(text, sizeof(text), "SCORE %d  BEST %d", s_dist / 10, s_best);
        gl_text_box((gl_w - gl_text_w(text, 1) - 6) / 2, 52, text, 1);
        gl_text_box((gl_w - gl_text_w("CLICK = AGAIN  HOLD = EXIT", 1) - 6) / 2, 74, "CLICK = AGAIN  HOLD = EXIT", 1);
        s_state = CS_OVER;
        s_timer = 0;
      }
      break;
    }
    case CS_OVER:
    default:
      ++s_timer;
      if (GL_CLICK(in) && (s_timer > GL_FRAMES(700))) {
        copter_start();
        s_state = CS_PLAY;
      } else {
        gl_idle();
      }
      break;
  }
}

const gl_game_t game_copter = { "COPTER", GL_LANDSCAPE, copter_start, copter_frame };

#endif /* GAME_ENABLE_COPTER */
