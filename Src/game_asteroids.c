/*
 * game_asteroids.c - Asteroids (landscape, no need to turn the clock)
 *
 *   wheel left / right   rotate the ship (BTN_A can be held at the same time)
 *   button (hold)        thrust
 *   the ship fires by itself, so three inputs are enough
 *
 * The background layer holds a dither-shaded moon (concentric discs of
 * decreasing gray, lit from the upper left) and a few stars; vector rocks and
 * the ship are drawn over it. Objects wrap around the screen edges.
 */
#include "clock_port_gl.h"
#include "clock_port_games_config.h"

#if GAME_ENABLE_ASTEROIDS


#define SCR_W           250
#define SCR_H           122
#define MAX_ROCKS       20
#define MAX_BULLETS     4
#define MAX_SPARKS      16
#define ROCK_VERTS      10
#define SHIP_R          4.0f
#define PI_F            3.14159265f

typedef enum { AS_TITLE = 0, AS_PLAY, AS_OVER } ast_state_t;

typedef struct {
  float x, y, vx, vy, ang, spin;
  int size;                          /* 0 small, 1 medium, 2 large */
  int8_t jitter[ROCK_VERTS];         /* radius variation, percent */
  bool on;
} rock_t;

typedef struct { float x, y, vx, vy; int life; bool on; } shot_t;

static ast_state_t s_state;
static rock_t s_rocks[MAX_ROCKS];
static shot_t s_shots[MAX_BULLETS];
static shot_t s_sparks[MAX_SPARKS];
static float s_x, s_y, s_vx, s_vy, s_ang;
static int s_lives, s_score, s_best, s_wave;
static int s_invuln, s_respawn, s_fire_cd, s_wave_delay, s_over_timer;
static bool s_ship_alive;

static const float k_radius[3] = {4.5f, 8.5f, 15.0f};
static const int k_points[3] = {100, 50, 20};

static void draw_background(void)
{
  gl_draw_to_bg(true);
  gl_clear();
  /* shaded moon: dark disc first, then lighter, smaller, shifted toward the light */
  const int cx = 205;
  const int cy = 98;
  for (int i = 0; i < 8; ++i) {
    gl_disc(cx - (i * 2), cy - (i * 2), 30 - (i * 3), gl_gray(8 - i));
  }
  for (int i = 0; i < 28; ++i) {
    gl_pset(gl_rand_n(SCR_W), gl_rand_n(SCR_H), GL_SET);
  }
  gl_draw_to_bg(false);
}

static void rock_make(rock_t *r, int size, float x, float y)
{
  memset(r, 0, sizeof(*r));
  r->on = true;
  r->size = size;
  r->x = x;
  r->y = y;
  float speed = (14.0f + (float)(gl_rand_n(22))) * (1.0f + ((float)s_wave * 0.07f)) * (1.0f + (0.35f * (float)(2 - size)));
  float dir = (float)gl_rand_n(628) / 100.0f;
  r->vx = cosf(dir) * speed;
  r->vy = sinf(dir) * speed;
  r->spin = ((float)gl_rand_n(200) - 100.0f) / 60.0f;
  for (int i = 0; i < ROCK_VERTS; ++i) {
    r->jitter[i] = (int8_t)gl_rand_range(-22, 18);
  }
}

static void spawn_wave(void)
{
  int count = 3 + s_wave;
  if (count > 8) {
    count = 8;
  }
  for (int i = 0; i < count; ++i) {
    for (int k = 0; k < MAX_ROCKS; ++k) {
      if (!s_rocks[k].on) {
        float x;
        float y;
        do {                                  /* keep clear of the ship */
          x = (float)gl_rand_n(SCR_W);
          y = (float)gl_rand_n(SCR_H);
        } while (((x - s_x) * (x - s_x)) + ((y - s_y) * (y - s_y)) < (50.0f * 50.0f));
        rock_make(&s_rocks[k], 2, x, y);
        break;
      }
    }
  }
}

static void ship_reset(void)
{
  s_x = SCR_W / 2.0f;
  s_y = SCR_H / 2.0f;
  s_vx = 0.0f;
  s_vy = 0.0f;
  s_ang = -PI_F / 2.0f;
  s_ship_alive = true;
  s_invuln = GL_FRAMES(2200);
  s_fire_cd = GL_FRAMES(300);
}

static void spark_burst(float x, float y, int n)
{
  for (int i = 0; (i < MAX_SPARKS) && (n > 0); ++i) {
    if (!s_sparks[i].on) {
      float a = (float)gl_rand_n(628) / 100.0f;
      float sp = 20.0f + (float)gl_rand_n(50);
      s_sparks[i].x = x;
      s_sparks[i].y = y;
      s_sparks[i].vx = cosf(a) * sp;
      s_sparks[i].vy = sinf(a) * sp;
      s_sparks[i].life = GL_FRAMES(500) + gl_rand_n(8);
      s_sparks[i].on = true;
      --n;
    }
  }
}

/* ---- Drawing with wrap-around -------------------------------------------- */
static void draw_poly(float cx, float cy, float ang, float radius, const int8_t *jit, int n)
{
  float px = 0.0f;
  float py = 0.0f;
  float fx = 0.0f;
  float fy = 0.0f;
  for (int i = 0; i <= n; ++i) {
    int k = i % n;
    float a = ang + ((2.0f * PI_F * (float)k) / (float)n);
    float r = radius * (1.0f + ((float)jit[k] / 100.0f));
    float x = cx + (cosf(a) * r);
    float y = cy + (sinf(a) * r);
    if (i == 0) {
      fx = x;
      fy = y;
    } else {
      gl_line((int)px, (int)py, (int)x, (int)y, GL_SET);
    }
    px = x;
    py = y;
  }
  (void)fx;
  (void)fy;
}

static void draw_ship_at(float x, float y)
{
  float c = cosf(s_ang);
  float s = sinf(s_ang);
  float nx = x + (c * 7.0f);
  float ny = y + (s * 7.0f);
  float lx = x + (cosf(s_ang + 2.5f) * 6.5f);
  float ly = y + (sinf(s_ang + 2.5f) * 6.5f);
  float rx = x + (cosf(s_ang - 2.5f) * 6.5f);
  float ry = y + (sinf(s_ang - 2.5f) * 6.5f);
  gl_line((int)nx, (int)ny, (int)lx, (int)ly, GL_SET);
  gl_line((int)nx, (int)ny, (int)rx, (int)ry, GL_SET);
  gl_line((int)lx, (int)ly, (int)(x - (c * 2.0f)), (int)(y - (s * 2.0f)), GL_SET);
  gl_line((int)rx, (int)ry, (int)(x - (c * 2.0f)), (int)(y - (s * 2.0f)), GL_SET);
}

static void draw_scene(bool thrusting)
{
  gl_restore_bg();
  for (int i = 0; i < MAX_ROCKS; ++i) {
    if (!s_rocks[i].on) {
      continue;
    }
    float r = k_radius[s_rocks[i].size] * 1.2f;
    for (int oy = -1; oy <= 1; ++oy) {
      for (int ox = -1; ox <= 1; ++ox) {
        float x = s_rocks[i].x + ((float)ox * SCR_W);
        float y = s_rocks[i].y + ((float)oy * SCR_H);
        if (((x + r) >= 0.0f) && ((x - r) < SCR_W) && ((y + r) >= 0.0f) && ((y - r) < SCR_H)) {
          draw_poly(x, y, s_rocks[i].ang, k_radius[s_rocks[i].size], s_rocks[i].jitter, ROCK_VERTS);
        }
      }
    }
  }
  if (s_ship_alive && (((s_invuln / 3) & 1) == 0 || (s_invuln == 0))) {
    for (int oy = -1; oy <= 1; ++oy) {
      for (int ox = -1; ox <= 1; ++ox) {
        float x = s_x + ((float)ox * SCR_W);
        float y = s_y + ((float)oy * SCR_H);
        if (((x + 9.0f) >= 0.0f) && ((x - 9.0f) < SCR_W) && ((y + 9.0f) >= 0.0f) && ((y - 9.0f) < SCR_H)) {
          draw_ship_at(x, y);
          if (thrusting && ((gl_frames & 1U) != 0U)) {
            float fx = x - (cosf(s_ang) * 4.0f);
            float fy = y - (sinf(s_ang) * 4.0f);
            gl_line((int)fx, (int)fy, (int)(x - (cosf(s_ang) * 10.0f)), (int)(y - (sinf(s_ang) * 10.0f)), GL_SET);
          }
        }
      }
    }
  }
  for (int i = 0; i < MAX_BULLETS; ++i) {
    if (s_shots[i].on) {
      gl_fill((int)s_shots[i].x - 1, (int)s_shots[i].y - 1, 2, 2, gl_pat_black);
    }
  }
  for (int i = 0; i < MAX_SPARKS; ++i) {
    if (s_sparks[i].on) {
      gl_pset((int)s_sparks[i].x, (int)s_sparks[i].y, GL_SET);
    }
  }
  /* HUD */
  char text[16];
  snprintf(text, sizeof(text), "%d", s_score);
  gl_text_box(2, 2, text, 1);
  for (int i = 0; i < s_lives; ++i) {
    gl_line(SCR_W - 8 - (i * 9), 4, SCR_W - 11 - (i * 9), 12, GL_SET);
    gl_line(SCR_W - 8 - (i * 9), 4, SCR_W - 5 - (i * 9), 12, GL_SET);
    gl_line(SCR_W - 11 - (i * 9), 12, SCR_W - 5 - (i * 9), 12, GL_SET);
  }
}

/* ---- Logic ---------------------------------------------------------------- */
static float wrap(float v, float limit)
{
  if (v < 0.0f) {
    return v + limit;
  }
  if (v >= limit) {
    return v - limit;
  }
  return v;
}

static void kill_ship(void)
{
  spark_burst(s_x, s_y, 14);
  s_ship_alive = false;
  --s_lives;
  s_respawn = GL_FRAMES(1500);
  if (s_lives <= 0) {
    s_state = AS_OVER;
    s_over_timer = 0;
    if (s_score > s_best) {
      s_best = s_score;
    }
  }
}

static void rock_hit(int idx)
{
  rock_t *r = &s_rocks[idx];
  s_score += k_points[r->size];
  spark_burst(r->x, r->y, 5);
  int size = r->size;
  float x = r->x;
  float y = r->y;
  r->on = false;
  if (size > 0) {
    for (int n = 0; n < 2; ++n) {
      for (int k = 0; k < MAX_ROCKS; ++k) {
        if (!s_rocks[k].on) {
          rock_make(&s_rocks[k], size - 1, x, y);
          break;
        }
      }
    }
  }
}

static void asteroids_start(void)
{
  memset(s_rocks, 0, sizeof(s_rocks));
  memset(s_shots, 0, sizeof(s_shots));
  memset(s_sparks, 0, sizeof(s_sparks));
  s_lives = 3;
  s_score = 0;
  s_wave = 0;
  s_wave_delay = 0;
  draw_background();
  ship_reset();
  s_invuln = 0;
  spawn_wave();
  draw_scene(false);
  s_state = AS_TITLE;
  gl_banner(30, "ASTEROIDS", "WHEEL=TURN  HOLD=THRUST", "CLICK TO START");
}

static void fire_shot(void)
{
  for (int i = 0; i < MAX_BULLETS; ++i) {
    if (!s_shots[i].on) {
      s_shots[i].x = s_x + (cosf(s_ang) * 7.0f);
      s_shots[i].y = s_y + (sinf(s_ang) * 7.0f);
      s_shots[i].vx = (cosf(s_ang) * 190.0f) + (s_vx * 0.5f);
      s_shots[i].vy = (sinf(s_ang) * 190.0f) + (s_vy * 0.5f);
      s_shots[i].life = GL_FRAMES(1100);
      s_shots[i].on = true;
      return;
    }
  }
}

static void play_frame(const gl_input_t *in)
{
  gl_exit_block();
  bool thrusting = false;
  if (s_ship_alive) {
    float turn = 3.6f * GL_DT;
    if (in->left)  { s_ang -= turn; }
    if (in->right) { s_ang += turn; }
    if (GL_ACT(in)) {
      thrusting = true;
      s_vx += cosf(s_ang) * 95.0f * GL_DT;
      s_vy += sinf(s_ang) * 95.0f * GL_DT;
    }
    float drag = 1.0f - (0.35f * GL_DT);
    s_vx *= drag;
    s_vy *= drag;
    float sp2 = (s_vx * s_vx) + (s_vy * s_vy);
    if (sp2 > (130.0f * 130.0f)) {
      float k = 130.0f / sqrtf(sp2);
      s_vx *= k;
      s_vy *= k;
    }
    s_x = wrap(s_x + (s_vx * GL_DT), SCR_W);
    s_y = wrap(s_y + (s_vy * GL_DT), SCR_H);
    if (s_invuln > 0) {
      --s_invuln;
    }
    if (--s_fire_cd <= 0) {
      fire_shot();
      s_fire_cd = GL_FRAMES(420);
    }
  } else if ((s_lives > 0) && (--s_respawn <= 0)) {
    bool clear = true;
    for (int i = 0; i < MAX_ROCKS; ++i) {
      if (s_rocks[i].on) {
        float dx = s_rocks[i].x - (SCR_W / 2.0f);
        float dy = s_rocks[i].y - (SCR_H / 2.0f);
        if (((dx * dx) + (dy * dy)) < (35.0f * 35.0f)) {
          clear = false;
        }
      }
    }
    if (clear) {
      ship_reset();
    }
  }

  int alive_rocks = 0;
  for (int i = 0; i < MAX_ROCKS; ++i) {
    rock_t *r = &s_rocks[i];
    if (!r->on) {
      continue;
    }
    ++alive_rocks;
    r->x = wrap(r->x + (r->vx * GL_DT), SCR_W);
    r->y = wrap(r->y + (r->vy * GL_DT), SCR_H);
    r->ang += r->spin * GL_DT;
  }
  for (int i = 0; i < MAX_BULLETS; ++i) {
    shot_t *b = &s_shots[i];
    if (!b->on) {
      continue;
    }
    b->x = wrap(b->x + (b->vx * GL_DT), SCR_W);
    b->y = wrap(b->y + (b->vy * GL_DT), SCR_H);
    if (--b->life <= 0) {
      b->on = false;
      continue;
    }
    for (int k = 0; k < MAX_ROCKS; ++k) {
      if (s_rocks[k].on) {
        float dx = s_rocks[k].x - b->x;
        float dy = s_rocks[k].y - b->y;
        float rr = k_radius[s_rocks[k].size] + 1.5f;
        if (((dx * dx) + (dy * dy)) < (rr * rr)) {
          b->on = false;
          rock_hit(k);
          break;
        }
      }
    }
  }
  if (s_ship_alive && (s_invuln == 0)) {
    for (int k = 0; k < MAX_ROCKS; ++k) {
      if (s_rocks[k].on) {
        float dx = s_rocks[k].x - s_x;
        float dy = s_rocks[k].y - s_y;
        float rr = k_radius[s_rocks[k].size] + SHIP_R;
        if (((dx * dx) + (dy * dy)) < (rr * rr)) {
          kill_ship();
          break;
        }
      }
    }
  }
  for (int i = 0; i < MAX_SPARKS; ++i) {
    if (s_sparks[i].on) {
      s_sparks[i].x += s_sparks[i].vx * GL_DT;
      s_sparks[i].y += s_sparks[i].vy * GL_DT;
      if (--s_sparks[i].life <= 0) {
        s_sparks[i].on = false;
      }
    }
  }
  if ((alive_rocks == 0) && (s_state == AS_PLAY)) {
    if (s_wave_delay == 0) {
      s_wave_delay = GL_FRAMES(1500);
    } else if (--s_wave_delay == 0) {
      ++s_wave;
      spawn_wave();
    }
  }
  draw_scene(thrusting);
}

static void asteroids_frame(const gl_input_t *in)
{
  switch (s_state) {
    case AS_TITLE:
      if (GL_PRESS(in)) {
        s_state = AS_PLAY;
        s_invuln = GL_FRAMES(1500);
        draw_scene(false);
      } else {
        gl_idle();
      }
      break;
    case AS_PLAY:
      play_frame(in);
      if (s_state == AS_OVER) {
        char text[24];
        snprintf(text, sizeof(text), "SCORE %d  BEST %d", s_score, s_best);
        gl_banner(26, "GAME OVER", text, "CLICK = AGAIN");
      }
      break;
    case AS_OVER:
    default:
      ++s_over_timer;
      if (GL_CLICK(in) && (s_over_timer > GL_FRAMES(600))) {
        asteroids_start();
        s_state = AS_PLAY;
        s_invuln = GL_FRAMES(1500);
      } else {
        gl_idle();
      }
      break;
  }
}

const gl_game_t game_asteroids = { "ASTEROIDS", GL_LANDSCAPE, asteroids_start, asteroids_frame };

#endif /* GAME_ENABLE_ASTEROIDS */
