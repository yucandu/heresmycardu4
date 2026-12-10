/*
 * game_lander.c - Lunar Lander (portrait: turn the clock 90 deg clockwise)
 *
 *   wheel left / right   rotate the lander
 *   button (hold)        main engine
 *   land on a pad: gentle (vertical speed, sideways speed and tilt all inside
 *   the limits shown in the HUD) and level. Narrow pads pay more.
 *
 * Terrain, stars and pads are drawn once into the background layer (terrain
 * is dither-filled, anchored to the world so it doesn't shimmer); each frame
 * only the lander, flame and HUD are drawn over a copy of it.
 */
#include "clock_port_gl.h"
#include "clock_port_games_config.h"

#if GAME_ENABLE_LANDER


#define W               122
#define H               250
#define PI_F            3.14159265f
#define MAX_PADS        2
#define SAFE_VY         28.0f
#define SAFE_VX         14.0f
#define SAFE_ANG        0.30f

typedef enum { LS_TITLE = 0, LS_FLY, LS_LANDED, LS_CRASH } lander_state_t;

typedef struct { int x0, x1, y, mult; } pad_t;

static lander_state_t s_state;
static int16_t s_ter[W];
static pad_t s_pads[MAX_PADS];
static float s_x, s_y, s_vx, s_vy, s_ang, s_fuel;
static int s_level, s_score, s_best, s_timer, s_last_bonus;
static bool s_thrust;

/* body outline (local x, y with y down); feet are the last two entries */
static const int8_t k_body[8][2] = {
  {-4, -6}, {4, -6}, {7, -2}, {5, 3}, {-5, 3}, {-7, -2}, {-4, -6}, {4, -6}
};
static const int8_t k_feet[2][2] = {{-9, 8}, {9, 8}};

static void rot(float lx, float ly, float *wx, float *wy)
{
  float c = cosf(s_ang);
  float s = sinf(s_ang);
  *wx = s_x + (lx * c) - (ly * s);
  *wy = s_y + (lx * s) + (ly * c);
}

/* ---- Terrain -------------------------------------------------------------- */
static void terrain_make(void)
{
  int y = gl_rand_range(205, 228);
  for (int x = 0; x < W; ++x) {
    y += gl_rand_range(-2, 2);
    if (y < 180) { y = 180; }
    if (y > 238) { y = 238; }
    s_ter[x] = (int16_t)y;
  }
  /* two pads: a wide one and a narrow, higher-paying one */
  int wide = 28 - (s_level * 2);
  int narrow = 16 - s_level;
  if (wide < 18) { wide = 18; }
  if (narrow < 11) { narrow = 11; }
  int w[MAX_PADS] = {wide, narrow};
  int mult[MAX_PADS] = {2, 5};
  int zone = (W - 10) / MAX_PADS;
  for (int p = 0; p < MAX_PADS; ++p) {
    int x0 = 5 + (p * zone) + gl_rand_n(zone - w[p]);
    int py = s_ter[x0 + (w[p] / 2)];
    for (int x = x0; x < (x0 + w[p]); ++x) {
      s_ter[x] = (int16_t)py;
    }
    s_pads[p].x0 = x0;
    s_pads[p].x1 = x0 + w[p] - 1;
    s_pads[p].y = py;
    s_pads[p].mult = mult[p];
  }
  /* soften the pad edges into the surrounding ground */
  for (int pass = 0; pass < 3; ++pass) {
    for (int x = 1; x < (W - 1); ++x) {
      bool on_pad = false;
      for (int p = 0; p < MAX_PADS; ++p) {
        if ((x >= (s_pads[p].x0 - 1)) && (x <= (s_pads[p].x1 + 1))) {
          on_pad = true;
        }
      }
      if (!on_pad) {
        s_ter[x] = (int16_t)((s_ter[x - 1] + s_ter[x] + s_ter[x + 1]) / 3);
      }
    }
  }
}

static void draw_background(void)
{
  gl_draw_to_bg(true);
  gl_clear();
  for (int i = 0; i < 40; ++i) {
    gl_pset(gl_rand_n(W), gl_rand_n(170), GL_SET);
  }
  /* a small shaded planet in the sky */
  for (int i = 0; i < 5; ++i) {
    gl_disc(96 - i, 120 - i, 10 - (i * 2), gl_gray(11 - (i * 2)));
  }
  for (int x = 0; x < W; ++x) {
    gl_vfill_phase(x, s_ter[x] + 2, H - s_ter[x] - 2, gl_gray(7), x);
  }
  for (int x = 0; x < (W - 1); ++x) {
    gl_line(x, s_ter[x], x + 1, s_ter[x + 1], GL_SET);
    gl_line(x, s_ter[x] + 1, x + 1, s_ter[x + 1] + 1, GL_SET);
  }
  for (int p = 0; p < MAX_PADS; ++p) {
    gl_fill(s_pads[p].x0, s_pads[p].y - 1, s_pads[p].x1 - s_pads[p].x0 + 1, 4, gl_pat_black);
    char text[4];
    snprintf(text, sizeof(text), "X%d", s_pads[p].mult);
    int tx = ((s_pads[p].x0 + s_pads[p].x1) / 2) - 6;
    gl_text(tx, s_pads[p].y - 12, text, 1, GL_SET);
  }
  gl_draw_to_bg(false);
}

/* ---- Rendering ------------------------------------------------------------ */
static void draw_lander(void)
{
  for (int i = 0; i < 7; ++i) {
    float ax, ay, bx, by;
    rot(k_body[i][0], k_body[i][1], &ax, &ay);
    rot(k_body[i + 1][0], k_body[i + 1][1], &bx, &by);
    gl_line((int)ax, (int)ay, (int)bx, (int)by, GL_SET);
  }
  for (int f = 0; f < 2; ++f) {
    float ax, ay, bx, by;
    rot((f == 0) ? -5.0f : 5.0f, 3.0f, &ax, &ay);
    rot(k_feet[f][0], k_feet[f][1] - 0.0f, &bx, &by);
    gl_line((int)ax, (int)ay, (int)bx, (int)by, GL_SET);
    float fx, fy;
    rot(k_feet[f][0] - 2.0f, k_feet[f][1], &fx, &fy);
    float gx, gy;
    rot(k_feet[f][0] + 2.0f, k_feet[f][1], &gx, &gy);
    gl_line((int)fx, (int)fy, (int)gx, (int)gy, GL_SET);
  }
  float cx, cy;
  rot(0.0f, -1.0f, &cx, &cy);                              /* window */
  gl_disc((int)cx, (int)cy, 2, gl_pat_white);
  gl_circle((int)cx, (int)cy, 2, GL_SET);
  if (s_thrust && (s_fuel > 0.0f)) {
    float ax, ay, bx, by, tx, ty;
    rot(-3.0f, 4.0f, &ax, &ay);
    rot(3.0f, 4.0f, &bx, &by);
    rot(0.0f, 10.0f + (float)gl_rand_n(6), &tx, &ty);
    gl_line((int)ax, (int)ay, (int)tx, (int)ty, GL_SET);
    gl_line((int)bx, (int)by, (int)tx, (int)ty, GL_SET);
  }
}

static void draw_hud(void)
{
  char text[24];
  gl_rect(2, 2, 44, 7, GL_SET);
  gl_fill(3, 3, (int)(s_fuel * 42.0f / 100.0f), 5, gl_pat_black);
  gl_text(50, 2, "FUEL", 1, GL_SET);
  snprintf(text, sizeof(text), "%d", s_score);
  gl_text(W - 2 - gl_text_w(text, 1), 2, text, 1, GL_SET);

  int vy = (int)s_vy;
  int vx = (int)s_vx;
  bool bad_vy = (s_vy > SAFE_VY);
  bool bad_vx = (s_vx > SAFE_VX) || (s_vx < -SAFE_VX);
  snprintf(text, sizeof(text), "VY %d%s", vy, bad_vy ? "!" : "");
  gl_text(2, 13, text, 1, GL_SET);
  snprintf(text, sizeof(text), "VX %d%s", vx, bad_vx ? "!" : "");
  gl_text(2, 23, text, 1, GL_SET);
}

static void lander_new_level(bool keep_fuel)
{
  terrain_make();
  draw_background();
  s_x = (float)gl_rand_range(40, 95);
  s_y = 40.0f;
  s_vx = (float)gl_rand_range(-14, 14);
  s_vy = 4.0f;
  s_ang = 0.0f;
  if (!keep_fuel) {
    s_fuel = 100.0f;
  } else {
    s_fuel += 40.0f;
    if (s_fuel > 100.0f) {
      s_fuel = 100.0f;
    }
  }
  s_thrust = false;
}

static void lander_start(void)
{
  s_level = 0;
  s_score = 0;
  lander_new_level(false);
  s_state = LS_TITLE;
  gl_restore_bg();
  draw_lander();
  draw_hud();
  gl_banner(90, "LANDER", "HOLD BUTTON=THRUST", "CLICK TO START");
}

static void finish(bool landed, int pad_index)
{
  s_timer = 0;
  char text[24];
  gl_restore_bg();
  draw_lander();
  draw_hud();
  if (landed) {
    s_last_bonus = s_pads[pad_index].mult * (50 + (int)s_fuel);
    s_score += s_last_bonus;
    if (s_score > s_best) {
      s_best = s_score;
    }
    s_state = LS_LANDED;
    snprintf(text, sizeof(text), "+%d", s_last_bonus);
    gl_banner(80, "LANDED", text, "CLICK = NEXT");
  } else {
    if (s_score > s_best) {
      s_best = s_score;
    }
    s_state = LS_CRASH;
    float cx, cy;
    rot(0.0f, 0.0f, &cx, &cy);
    for (int r = 6; r <= 16; r += 5) {
      gl_circle((int)cx, (int)cy, r, GL_SET);
    }
    snprintf(text, sizeof(text), "SCORE %d", s_score);
    gl_banner(80, "CRASHED", text, "CLICK = AGAIN");
  }
}

static void fly_step(const gl_input_t *in)
{
  gl_exit_block();
  float turn = 2.4f * GL_DT;
  if (in->left)  { s_ang -= turn; }
  if (in->right) { s_ang += turn; }
  if (s_ang > 1.9f)  { s_ang = 1.9f; }
  if (s_ang < -1.9f) { s_ang = -1.9f; }

  s_thrust = GL_ACT(in) && (s_fuel > 0.0f);
  float gravity = 24.0f + (2.0f * (float)s_level);
  s_vy += gravity * GL_DT;
  if (s_thrust) {
    s_vx += sinf(s_ang) * 68.0f * GL_DT;
    s_vy -= cosf(s_ang) * 68.0f * GL_DT;
    s_fuel -= 13.0f * GL_DT;
    if (s_fuel < 0.0f) {
      s_fuel = 0.0f;
    }
  }
  s_x += s_vx * GL_DT;
  s_y += s_vy * GL_DT;
  if (s_x < 0.0f)  { s_x += (float)W; }
  if (s_x >= (float)W) { s_x -= (float)W; }
  if (s_y < 0.0f) {
    s_y = 0.0f;
    s_vy = 0.0f;
  }

  /* contact test: feet and body corners against the terrain */
  bool contact = false;
  float foot_x[2];
  float foot_y[2];
  for (int f = 0; f < 2; ++f) {
    rot(k_feet[f][0], k_feet[f][1], &foot_x[f], &foot_y[f]);
    int tx = (int)foot_x[f];
    if ((tx >= 0) && (tx < W) && ((int)foot_y[f] >= s_ter[tx])) {
      contact = true;
    }
  }
  bool body_hit = false;
  for (int i = 0; i < 6; ++i) {
    float bx, by;
    rot(k_body[i][0], k_body[i][1], &bx, &by);
    int tx = (int)bx;
    if ((tx >= 0) && (tx < W) && ((int)by >= s_ter[tx])) {
      body_hit = true;
    }
  }
  if (contact || body_hit) {
    int on_pad = -1;
    for (int p = 0; p < MAX_PADS; ++p) {
      if (((int)foot_x[0] >= s_pads[p].x0) && ((int)foot_x[1] <= s_pads[p].x1) &&
          ((int)foot_x[1] >= s_pads[p].x0) && ((int)foot_x[0] <= s_pads[p].x1)) {
        on_pad = p;
      }
    }
    bool gentle = (s_vy <= SAFE_VY) && (s_vx <= SAFE_VX) && (s_vx >= -SAFE_VX) &&
                  (s_ang <= SAFE_ANG) && (s_ang >= -SAFE_ANG);
    finish((on_pad >= 0) && gentle && !body_hit, on_pad);
    return;
  }
  gl_restore_bg();
  draw_lander();
  draw_hud();
}

static void lander_frame(const gl_input_t *in)
{
  switch (s_state) {
    case LS_TITLE:
      if (GL_PRESS(in)) {
        s_state = LS_FLY;
      } else {
        gl_idle();
      }
      break;
    case LS_FLY:
      fly_step(in);
      break;
    case LS_LANDED:
      ++s_timer;
      if (GL_CLICK(in) && (s_timer > GL_FRAMES(500))) {
        ++s_level;
        lander_new_level(true);
        s_state = LS_FLY;
      } else {
        gl_idle();
      }
      break;
    case LS_CRASH:
    default:
      ++s_timer;
      if (GL_CLICK(in) && (s_timer > GL_FRAMES(500))) {
        lander_start();
        s_state = LS_FLY;
      } else {
        gl_idle();
      }
      break;
  }
}

const gl_game_t game_lander = { "LANDER", GL_PORTRAIT, lander_start, lander_frame };

#endif /* GAME_ENABLE_LANDER */
