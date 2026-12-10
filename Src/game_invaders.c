/*
 * game_invaders.c - Space Invaders (portrait: turn the clock 90 deg clockwise)
 *
 *   wheel left / right   move the cannon
 *   button               fire (hold for auto-fire)
 *
 * Six columns of five aliens (squid, crab, octopus - two animation frames
 * each). The four bunkers live in the background layer; bullets test the
 * background pixel under them and bite a hole out of the bunker, so damage
 * persists without any per-bunker bookkeeping. The swarm speeds up as it thins.
 */
#include "clock_port_gl.h"
#include "clock_port_games_config.h"

#if GAME_ENABLE_INVADERS


#define W               122
#define H               250
#define COLS            6
#define ROWS            5
#define PITCH_X         15
#define PITCH_Y         13
#define SWARM_W         ((COLS - 1) * PITCH_X + 12)
#define PLAYER_Y        236
#define BUNKER_Y        208
#define MAX_ABULLETS    3
#define UFO_Y           20

typedef enum { IS_TITLE = 0, IS_PLAY, IS_HIT, IS_OVER } inv_state_t;

static const char *const k_squid[2][8] = {
  {"...XX...", "..XXXX..", ".XXXXXX.", "XX.XX.XX", "XXXXXXXX", "..X..X..", ".X.XX.X.", "X.X..X.X"},
  {"...XX...", "..XXXX..", ".XXXXXX.", "XX.XX.XX", "XXXXXXXX", ".X.XX.X.", "X......X", ".X....X."}
};
static const char *const k_crab[2][8] = {
  {"..X.....X..", "...X...X...", "..XXXXXXX..", ".XX.XXX.XX.", "XXXXXXXXXXX", "X.XXXXXXX.X", "X.X.....X.X", "...XX.XX..."},
  {"..X.....X..", "X..X...X..X", "X.XXXXXXX.X", "XXX.XXX.XXX", "XXXXXXXXXXX", ".XXXXXXXXX.", "..X.....X..", ".X.......X."}
};
static const char *const k_octo[2][8] = {
  {"....XXXX....", ".XXXXXXXXXX.", "XXXXXXXXXXXX", "XXX..XX..XXX", "XXXXXXXXXXXX", "...XX..XX...", "..XX.XX.XX..", "XX........XX"},
  {"....XXXX....", ".XXXXXXXXXX.", "XXXXXXXXXXXX", "XXX..XX..XXX", "XXXXXXXXXXXX", "..XXX..XXX..", ".XX..XX..XX.", "..XX....XX.."}
};
static const char *const k_cannon[7] = {
  ".....X.....", "....XXX....", "....XXX....", ".XXXXXXXXX.", "XXXXXXXXXXX", "XXXXXXXXXXX", "XXXXXXXXXXX"
};
static const char *const k_ufo[7] = {
  "....XXXXXX....", "..XXXXXXXXXX..", ".XXXXXXXXXXXX.", "XX.XX.XX.XX.XX", "XXXXXXXXXXXXXX", "..XX..XX..XX..", "...X......X..."
};

static inv_state_t s_state;
static bool s_alive[ROWS][COLS];
static int s_swarm_x, s_swarm_y, s_dir, s_anim, s_alive_n;
static int s_step_count;
static float s_cx;
static bool s_shot_on;
static float s_shot_x, s_shot_y;
static struct { bool on; float x, y; int zig; } s_ab[MAX_ABULLETS];
static int s_lives, s_score, s_best, s_wave, s_fire_cd, s_timer, s_enemy_cd;
static bool s_ufo_on;
static float s_ufo_x;
static int s_ufo_dir, s_ufo_cd, s_ufo_flash;
static int s_ufo_score;
static int s_hit_timer;

static int row_type(int r) { return (r == 0) ? 0 : ((r < 3) ? 1 : 2); }

static void draw_alien(int x, int y, int type, int anim)
{
  if (type == 0) {
    gl_sprite(x + 2, y, k_squid[anim], 8);
  } else if (type == 1) {
    gl_sprite(x, y, k_crab[anim], 8);
  } else {
    gl_sprite(x, y, k_octo[anim], 8);
  }
}

static void draw_background(void)
{
  gl_draw_to_bg(true);
  gl_clear();
  gl_hline(0, 247, W, GL_SET);
  gl_fill(0, 248, W, 2, gl_gray(8));
  for (int b = 0; b < 4; ++b) {
    int bx = 9 + (b * 29);
    gl_fill(bx + 3, BUNKER_Y, 16, 14, gl_gray(13));
    gl_fill(bx, BUNKER_Y + 4, 22, 10, gl_gray(13));
    gl_fill(bx + 7, BUNKER_Y + 9, 8, 5, gl_pat_white);        /* arch */
    gl_hline(bx + 3, BUNKER_Y, 16, GL_SET);                    /* crisp top edge */
  }
  gl_draw_to_bg(false);
}

static int swarm_interval(void)
{
  int ms = 70 + (s_alive_n * 17);
  if (s_wave > 0) {
    ms -= s_wave * 25;
  }
  if (ms < 45) {
    ms = 45;
  }
  return GL_FRAMES(ms);
}

static void new_wave(void)
{
  for (int r = 0; r < ROWS; ++r) {
    for (int c = 0; c < COLS; ++c) {
      s_alive[r][c] = true;
    }
  }
  s_alive_n = ROWS * COLS;
  int drop = (s_wave > 4) ? 4 : s_wave;
  s_swarm_x = (W - SWARM_W) / 2;
  s_swarm_y = 42 + (drop * 7);
  s_dir = 1;
  s_anim = 0;
  s_step_count = 0;
  s_shot_on = false;
  memset(s_ab, 0, sizeof(s_ab));
  s_enemy_cd = GL_FRAMES(900);
  s_ufo_on = false;
  s_ufo_cd = GL_FRAMES(9000);
  draw_background();
}

static void draw_scene(void)
{
  gl_restore_bg();
  for (int r = 0; r < ROWS; ++r) {
    for (int c = 0; c < COLS; ++c) {
      if (s_alive[r][c]) {
        draw_alien(s_swarm_x + (c * PITCH_X), s_swarm_y + (r * PITCH_Y), row_type(r), s_anim);
      }
    }
  }
  if (s_state != IS_HIT || ((s_hit_timer / 3) & 1) == 0) {
    gl_sprite((int)s_cx - 5, PLAYER_Y, k_cannon, 7);
  }
  if (s_shot_on) {
    gl_fill((int)s_shot_x, (int)s_shot_y, 1, 5, gl_pat_black);
  }
  for (int i = 0; i < MAX_ABULLETS; ++i) {
    if (s_ab[i].on) {
      int zx = (((int)s_ab[i].y >> 2) & 1) ? 1 : -1;
      gl_pset((int)s_ab[i].x + zx, (int)s_ab[i].y, GL_SET);
      gl_pset((int)s_ab[i].x, (int)s_ab[i].y + 1, GL_SET);
      gl_pset((int)s_ab[i].x - zx, (int)s_ab[i].y + 2, GL_SET);
      gl_pset((int)s_ab[i].x, (int)s_ab[i].y + 3, GL_SET);
    }
  }
  if (s_ufo_on) {
    if (s_ufo_flash > 0) {
      char t[8];
      snprintf(t, sizeof(t), "%d", s_ufo_score);
      gl_text((int)s_ufo_x, UFO_Y, t, 1, GL_SET);
    } else {
      gl_sprite((int)s_ufo_x, UFO_Y, k_ufo, 7);
    }
  }
  char text[16];
  snprintf(text, sizeof(text), "%d", s_score);
  gl_text(3, 3, text, 1, GL_SET);
  for (int i = 0; i < s_lives - 1; ++i) {
    gl_sprite(W - 14 - (i * 13), 2, k_cannon, 7);
  }
}

static void inv_start(void)
{
  s_lives = 3;
  s_score = 0;
  s_wave = 0;
  s_cx = (float)(W / 2);
  s_fire_cd = 0;
  new_wave();
  s_state = IS_TITLE;
  draw_scene();
  gl_banner(100, "INVADERS", "HOLD/CLICK = FIRE", "CLICK TO START");
}

static void bite(int x, int y)
{
  gl_draw_to_bg(true);
  gl_disc(x, y, 3, gl_pat_white);
  gl_draw_to_bg(false);
}

static void kill_alien(int r, int c)
{
  s_alive[r][c] = false;
  --s_alive_n;
  s_score += (row_type(r) == 0) ? 30 : ((row_type(r) == 1) ? 20 : 10);
}

static void swarm_step(void)
{
  int minc = COLS;
  int maxc = -1;
  int lowest = -1;
  for (int r = 0; r < ROWS; ++r) {
    for (int c = 0; c < COLS; ++c) {
      if (s_alive[r][c]) {
        minc = (c < minc) ? c : minc;
        maxc = (c > maxc) ? c : maxc;
        lowest = (r > lowest) ? r : lowest;
      }
    }
  }
  if (maxc < 0) {
    return;
  }
  int left = s_swarm_x + (minc * PITCH_X);
  int right = s_swarm_x + (maxc * PITCH_X) + 12;
  s_anim ^= 1;
  if (((s_dir > 0) && ((right + 2) >= (W - 2))) || ((s_dir < 0) && ((left - 2) <= 2))) {
    s_dir = -s_dir;
    s_swarm_y += 7;
  } else {
    s_swarm_x += s_dir * 2;
  }
  if ((s_swarm_y + (lowest * PITCH_Y) + 8) >= (PLAYER_Y - 2)) {
    s_lives = 0;
  }
}

static void enemy_fire(void)
{
  int slot = -1;
  for (int i = 0; i < MAX_ABULLETS; ++i) {
    if (!s_ab[i].on) {
      slot = i;
      break;
    }
  }
  if (slot < 0) {
    return;
  }
  /* pick a column, shoot from its lowest alien; favour the column above the cannon */
  int col = gl_rand_n(COLS);
  if (gl_rand_n(3) == 0) {
    col = ((int)s_cx - s_swarm_x) / PITCH_X;
    col = (col < 0) ? 0 : ((col >= COLS) ? (COLS - 1) : col);
  }
  for (int r = ROWS - 1; r >= 0; --r) {
    if (s_alive[r][col]) {
      s_ab[slot].on = true;
      s_ab[slot].x = (float)(s_swarm_x + (col * PITCH_X) + 6);
      s_ab[slot].y = (float)(s_swarm_y + (r * PITCH_Y) + 9);
      return;
    }
  }
}

static void play_step(const gl_input_t *in)
{
  gl_exit_block();
  int dir = (in->right ? 1 : 0) - (in->left ? 1 : 0);
  s_cx += (float)dir * 105.0f * GL_DT;
  if (s_cx < 7.0f) { s_cx = 7.0f; }
  if (s_cx > (float)(W - 7)) { s_cx = (float)(W - 7); }

  if (s_fire_cd > 0) {
    --s_fire_cd;
  }
  if (GL_ACT(in) && !s_shot_on && (s_fire_cd == 0)) {
    s_shot_on = true;
    s_shot_x = s_cx;
    s_shot_y = (float)(PLAYER_Y - 4);
    s_fire_cd = GL_FRAMES(250);
  }
  if (s_shot_on) {
    s_shot_y -= 230.0f * GL_DT;
    int hy = (int)s_shot_y;
    if (hy < 12) {
      s_shot_on = false;
    } else if (gl_bg_pget((int)s_shot_x, hy)) {
      bite((int)s_shot_x, hy);
      s_shot_on = false;
    } else {
      for (int r = 0; r < ROWS && s_shot_on; ++r) {
        for (int c = 0; c < COLS; ++c) {
          int ax = s_swarm_x + (c * PITCH_X);
          int ay = s_swarm_y + (r * PITCH_Y);
          if (s_alive[r][c] && ((int)s_shot_x >= ax) && ((int)s_shot_x < (ax + 12)) && (hy >= ay) && (hy < (ay + 8))) {
            kill_alien(r, c);
            s_shot_on = false;
            break;
          }
        }
      }
      if (s_shot_on && s_ufo_on && (s_ufo_flash == 0) && (hy >= UFO_Y) && (hy < (UFO_Y + 7)) &&
          ((int)s_shot_x >= (int)s_ufo_x) && ((int)s_shot_x < ((int)s_ufo_x + 14))) {
        s_ufo_score = 50 * gl_rand_range(1, 6);
        s_score += s_ufo_score;
        s_ufo_flash = GL_FRAMES(700);
        s_shot_on = false;
      }
    }
  }

  if (++s_step_count >= swarm_interval()) {
    s_step_count = 0;
    swarm_step();
  }
  if (--s_enemy_cd <= 0) {
    enemy_fire();
    int base = 900 - (s_wave * 80) - ((ROWS * COLS - s_alive_n) * 12);
    s_enemy_cd = GL_FRAMES((base < 280) ? 280 : base);
  }
  for (int i = 0; i < MAX_ABULLETS; ++i) {
    if (!s_ab[i].on) {
      continue;
    }
    s_ab[i].y += 95.0f * GL_DT;
    int by = (int)s_ab[i].y + 3;
    if (by >= 248) {
      s_ab[i].on = false;
    } else if (gl_bg_pget((int)s_ab[i].x, by)) {
      bite((int)s_ab[i].x, by);
      s_ab[i].on = false;
    } else if ((by >= PLAYER_Y) && ((int)s_ab[i].x >= ((int)s_cx - 5)) && ((int)s_ab[i].x <= ((int)s_cx + 5))) {
      s_ab[i].on = false;
      --s_lives;
      s_state = IS_HIT;
      s_hit_timer = 0;
    }
  }
  if (s_ufo_on) {
    if (s_ufo_flash > 0) {
      if (--s_ufo_flash == 0) {
        s_ufo_on = false;
      }
    } else {
      s_ufo_x += (float)s_ufo_dir * 40.0f * GL_DT;
      if ((s_ufo_x < -16.0f) || (s_ufo_x > (float)(W + 2))) {
        s_ufo_on = false;
      }
    }
  } else if (--s_ufo_cd <= 0) {
    s_ufo_on = true;
    s_ufo_dir = (gl_rand_n(2) == 0) ? 1 : -1;
    s_ufo_x = (s_ufo_dir > 0) ? -14.0f : (float)W;
    s_ufo_flash = 0;
    s_ufo_cd = GL_FRAMES(15000);
  }
  if (s_alive_n == 0) {
    ++s_wave;
    new_wave();
  }
  if (s_lives <= 0) {
    s_state = IS_OVER;
    s_timer = 0;
    if (s_score > s_best) {
      s_best = s_score;
    }
  }
}

static void inv_frame(const gl_input_t *in)
{
  switch (s_state) {
    case IS_TITLE:
      if (GL_PRESS(in)) {
        s_state = IS_PLAY;
        draw_scene();
      } else {
        gl_idle();
      }
      return;
    case IS_PLAY:
      play_step(in);
      draw_scene();
      if (s_state == IS_OVER) {
        char text[24];
        snprintf(text, sizeof(text), "SCORE %d", s_score);
        gl_banner(100, "GAME OVER", text, "CLICK = AGAIN");
      }
      return;
    case IS_HIT:
      gl_exit_block();
      memset(s_ab, 0, sizeof(s_ab));
      if (++s_hit_timer > GL_FRAMES(1200)) {
        if (s_lives <= 0) {
          s_state = IS_OVER;
        } else {
          s_state = IS_PLAY;
          s_shot_on = false;
        }
        if (s_state == IS_OVER) {
          char text[24];
          snprintf(text, sizeof(text), "SCORE %d", s_score);
          if (s_score > s_best) {
            s_best = s_score;
          }
          draw_scene();
          gl_banner(100, "GAME OVER", text, "CLICK = AGAIN");
          s_timer = 0;
          return;
        }
      }
      draw_scene();
      return;
    case IS_OVER:
    default:
      ++s_timer;
      if (GL_CLICK(in) && (s_timer > GL_FRAMES(600))) {
        inv_start();
        s_state = IS_PLAY;
        draw_scene();
      } else {
        gl_idle();
      }
      return;
  }
}

const gl_game_t game_invaders = { "INVADERS", GL_PORTRAIT, inv_start, inv_frame };

#endif /* GAME_ENABLE_INVADERS */
