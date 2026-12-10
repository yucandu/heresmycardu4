/*
 * game_hopper.c - endless jumper in the style of Doodle Jump (portrait)
 *
 *   wheel left / right   steer (hard = full speed, slight = gentle); the screen edges wrap
 *   the hopper bounces by itself - land on platforms to climb
 *
 * Platforms: solid = normal, gray with outline = moves sideways, hatched =
 * crumbles after one bounce, coil on top = super spring. The sky is a
 * dithered gradient (kept in the background layer); the whole scene scrolls
 * every frame, so this is the one game that sends a full frame each time.
 */
#include "clock_port_gl.h"
#include "clock_port_games_config.h"

#if GAME_ENABLE_HOPPER


#define W               122
#define H               250
#define PLAT_W          24
#define PLAT_H          5
#define MAX_PLAT        12
#define PLAYER_W        11
#define PLAYER_H        12
#define GRAVITY         560.0f
#define JUMP_V          -330.0f
#define SPRING_V        -520.0f
#define CAM_TARGET      95.0f

typedef enum { HS_TITLE = 0, HS_PLAY, HS_OVER } hop_state_t;
typedef enum { PT_NORMAL = 0, PT_MOVING, PT_CRUMBLE, PT_SPRING } plat_type_t;

typedef struct {
  float x, y, vx;               /* y is a world coordinate (up = smaller) */
  uint8_t type;
  bool on, broken;
} plat_t;

static hop_state_t s_state;
static plat_t s_plat[MAX_PLAT];
static float s_px, s_py, s_vx, s_vy;      /* player: left edge x, top y (world) */
static float s_cam;                        /* world y of the top of the screen */
static float s_next_y;                     /* world y where the next platform goes */
static int s_score, s_best, s_timer;
static bool s_face_right;

static const char *const k_hopper[PLAYER_H] = {
  "...XXXXX...", "..XXXXXXX..", ".XXXXXXXXX.", ".XXoXXXoXX.", ".XXoXXXoXX.", ".XXXXXXXXX.",
  ".XXXXXXXXX.", "..XXXXXXX..", "...XXXXX...", "..X.X.X.X..", ".X..X.X..X.", "XX.......XX"
};

static void draw_sky(void)
{
  gl_draw_to_bg(true);
  gl_clear();
  /* 10 bands, light at the bottom, a little darker toward the top */
  static const uint8_t k_band[10] = {4, 3, 3, 2, 2, 1, 1, 0, 0, 0};
  for (int b = 0; b < 10; ++b) {
    gl_fill(0, b * 25, W, 25, gl_gray(k_band[b]));
  }
  gl_draw_to_bg(false);
}

static void plat_make(plat_t *p, float y)
{
  p->on = true;
  p->broken = false;
  p->y = y;
  p->x = (float)gl_rand_n(W - PLAT_W);
  p->vx = 0.0f;
  int hard = (int)(-s_cam / 400.0f);                  /* more variety higher up */
  int r = gl_rand_n(100);
  if (r < 52 - (hard * 3)) {
    p->type = PT_NORMAL;
  } else if (r < 72) {
    p->type = PT_MOVING;
    p->vx = (gl_rand_n(2) == 0) ? 30.0f : -30.0f;
    p->vx *= 1.0f + ((float)((hard > 3) ? 3 : hard) * 0.25f);
  } else if (r < 90) {
    p->type = PT_CRUMBLE;
  } else {
    p->type = PT_SPRING;
  }
  if (y > (s_py + 60.0f) || (s_next_y > (s_cam + H - 20))) {
    p->type = PT_NORMAL;
    p->vx = 0.0f;
  }
}

static void hopper_start(void)
{
  memset(s_plat, 0, sizeof(s_plat));
  s_cam = 0.0f;
  s_score = 0;
  s_vx = 0.0f;
  s_vy = JUMP_V;
  s_face_right = true;
  s_px = (float)((W - PLAYER_W) / 2);
  s_py = 214.0f;
  s_cam = s_py - 190.0f;
  s_next_y = s_cam + (float)H - 14.0f;
  /* a solid starting platform under the hopper */
  s_plat[0].on = true;
  s_plat[0].type = PT_NORMAL;
  s_plat[0].x = (float)((W - PLAT_W) / 2);
  s_plat[0].y = s_py + PLAYER_H + 2.0f;
  s_next_y = s_plat[0].y - 40.0f;
  for (int i = 1; i < MAX_PLAT; ++i) {
    plat_make(&s_plat[i], s_next_y);
    s_next_y -= (float)gl_rand_range(34, 58);
  }
  draw_sky();
  s_state = HS_TITLE;
}

static void draw_plat(const plat_t *p, float cam)
{
  int x = (int)p->x;
  int y = (int)(p->y - cam);
  if ((y < -8) || (y > (H + 8))) {
    return;
  }
  switch (p->type) {
    case PT_MOVING:
      gl_fill(x, y, PLAT_W, PLAT_H, gl_gray(10));
      gl_rect(x, y, PLAT_W, PLAT_H, GL_SET);
      break;
    case PT_CRUMBLE:
      gl_fill(x, y, PLAT_W, PLAT_H, gl_pat_hatch);
      gl_rect(x, y, PLAT_W, PLAT_H, GL_SET);
      if (p->broken) {
        gl_fill(x + 9, y, 6, PLAT_H, gl_pat_white);       /* the crack */
      }
      break;
    case PT_SPRING:
      gl_fill(x, y, PLAT_W, PLAT_H, gl_pat_black);
      gl_hline(x + 2, y + 1, PLAT_W - 4, GL_CLR);
      gl_hline(x + 9, y - 3, 6, GL_SET);                  /* coil */
      gl_hline(x + 10, y - 2, 4, GL_SET);
      gl_rect(x + 9, y - 6, 6, 3, GL_SET);
      break;
    default:
      gl_fill(x, y, PLAT_W, PLAT_H, gl_pat_black);
      gl_hline(x + 2, y + 1, PLAT_W - 4, GL_CLR);         /* highlight: a little bevel */
      break;
  }
}

static void draw_scene(void)
{
  gl_restore_bg();
  for (int i = 0; i < MAX_PLAT; ++i) {
    if (s_plat[i].on) {
      draw_plat(&s_plat[i], s_cam);
    }
  }
  int px = (int)s_px;
  int py = (int)(s_py - s_cam);
  for (int ox = -W; ox <= W; ox += W) {                   /* wrap-around copy */
    if (((px + ox + PLAYER_W) > 0) && ((px + ox) < W)) {
      gl_fill(px + ox, py, PLAYER_W, PLAYER_H, gl_pat_white);
      gl_sprite(px + ox, py, k_hopper, PLAYER_H);
      if (!s_face_right) {
        gl_pset(px + ox + 3, py + 3, GL_SET);             /* look the other way */
        gl_pset(px + ox + 7, py + 3, GL_CLR);
      }
    }
  }
  char text[12];
  snprintf(text, sizeof(text), "%d", s_score);
  gl_text_box(2, 2, text, 1);
}

static void update_platforms(void)
{
  for (int i = 0; i < MAX_PLAT; ++i) {
    plat_t *p = &s_plat[i];
    if (!p->on) {
      continue;
    }
    if (p->type == PT_MOVING) {
      p->x += p->vx * GL_DT;
      if (p->x < 0.0f) { p->x = 0.0f; p->vx = -p->vx; }
      if (p->x > (float)(W - PLAT_W)) { p->x = (float)(W - PLAT_W); p->vx = -p->vx; }
    }
    if ((p->y - s_cam) > (float)(H + 10)) {               /* fell off the bottom: recycle on top */
      plat_make(p, s_next_y);
      s_next_y -= (float)gl_rand_range(34, 52 + ((int)(-s_cam / 600.0f) * 4));
      if ((s_next_y - s_cam) < -200.0f) {
        s_next_y = s_cam - 20.0f;
      }
    }
  }
}

static void play_step(const gl_input_t *in)
{
  gl_exit_block();
  float target = 0.0f;
  if (in->right) {
    target = in->slow_right ? 40.0f : 105.0f;
    s_face_right = true;
  }
  if (in->left) {
    target = in->slow_left ? -40.0f : -105.0f;
    s_face_right = false;
  }
  float k = 10.0f * GL_DT;
  s_vx += (target - s_vx) * ((k > 1.0f) ? 1.0f : k);
  s_px += s_vx * GL_DT;
  if (s_px < (float)(-PLAYER_W / 2)) { s_px += (float)W; }
  if (s_px > (float)(W - (PLAYER_W / 2))) { s_px -= (float)W; }

  float prev_feet = s_py + PLAYER_H;
  s_vy += GRAVITY * GL_DT;
  s_py += s_vy * GL_DT;
  float feet = s_py + PLAYER_H;

  if (s_vy > 0.0f) {
    for (int i = 0; i < MAX_PLAT; ++i) {
      plat_t *p = &s_plat[i];
      if (!p->on || p->broken) {
        continue;
      }
      float cx = s_px + (PLAYER_W * 0.5f);
      bool over = ((cx + 3.0f) >= p->x) && ((cx - 3.0f) <= (p->x + PLAT_W));
      if (over && (prev_feet <= (p->y + 1.0f)) && (feet >= p->y)) {
        s_py = p->y - PLAYER_H;
        if (p->type == PT_SPRING) {
          s_vy = SPRING_V;
        } else {
          s_vy = JUMP_V;
        }
        if (p->type == PT_CRUMBLE) {
          p->broken = true;
          s_vy = JUMP_V * 0.8f;
        }
        break;
      }
    }
  }
  /* broken platforms fall away */
  for (int i = 0; i < MAX_PLAT; ++i) {
    if (s_plat[i].on && s_plat[i].broken) {
      s_plat[i].y += 160.0f * GL_DT;
    }
  }

  float want = s_py - CAM_TARGET;
  if (want < s_cam) {
    s_cam = want;
  }
  int score = (int)(-(s_cam - (214.0f - 190.0f)) / 8.0f);
  if (score > s_score) {
    s_score = score;
  }
  update_platforms();
  if ((s_py - s_cam) > (float)(H + 6)) {
    s_state = HS_OVER;
    s_timer = 0;
    if (s_score > s_best) {
      s_best = s_score;
    }
  }
}

static void hopper_frame(const gl_input_t *in)
{
  switch (s_state) {
    case HS_TITLE:
      draw_scene();
      gl_banner(60, "HOPPER", "STEER WITH WHEEL", "CLICK TO START");
      if (GL_PRESS(in)) {
        s_state = HS_PLAY;
      } else {
        gl_idle();
      }
      break;
    case HS_PLAY:
      play_step(in);
      draw_scene();
      if (s_state == HS_OVER) {
        char score_text[16];
        char best_text[16];
        snprintf(score_text, sizeof(score_text), "SCORE %d", s_score);
        snprintf(best_text, sizeof(best_text), "BEST %d", s_best);
        gl_banner(80, "GAME OVER", score_text, best_text);
        gl_text_box((W - gl_text_w("CLICK = AGAIN", 1) - 6) / 2, 134, "CLICK = AGAIN", 1);
      }
      break;
    case HS_OVER:
    default:
      ++s_timer;
      if (GL_CLICK(in) && (s_timer > GL_FRAMES(600))) {
        hopper_start();
        s_state = HS_PLAY;
      } else {
        gl_idle();
      }
      break;
  }
}

const gl_game_t game_hopper = { "HOPPER", GL_PORTRAIT, hopper_start, hopper_frame };

#endif /* GAME_ENABLE_HOPPER */
