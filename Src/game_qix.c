/*
 * game_qix.c - Qix-style territory game (landscape, no need to turn the clock)
 *
 *   wheel left / right   turn your marker 90 degrees (a short line shows its heading)
 *   button (hold)        move in that direction
 *
 * Walk along the edge of the claimed area. Hold the button while heading into
 * the open field to draw a line; when it reaches the edge again, everything on
 * the side that does not contain the Qix is claimed and shaded with its own
 * dither pattern. Touching your unfinished line with the Qix, or meeting a
 * Spark on the edge, costs a life. Claim 75 % to clear the level.
 *
 * The playfield is a 82 x 36 grid of 3 px cells. The claimed area is redrawn
 * into the background layer only when a capture happens.
 */
#include "clock_port_gl.h"
#include "clock_port_games_config.h"

#if GAME_ENABLE_QIX


#define GW              82
#define GH              36
#define CELL            3
#define OX              2
#define OY              13
#define OPEN_TOTAL      ((GW - 2) * (GH - 2))
#define WIN_PERCENT     75
#define TRAIL_MAX       500
#define MAX_SPARKS      3
#define CELL_OPEN       0
#define CELL_TRAIL      9
#define CELL_MARK       8     /* temporary flood-fill mark */

typedef enum { QS_TITLE = 0, QS_PLAY, QS_DEAD, QS_LEVEL, QS_OVER } qix_state_t;

typedef struct { float x, y, vx, vy; } qpoint_t;
typedef struct { int x, y, dir; int px, py; } spark_t;

static qix_state_t s_state;
static uint8_t s_g[GH][GW];
static int s_mx, s_my, s_dir;
static bool s_drawing;
static uint16_t s_trail[TRAIL_MAX];
static int s_trail_n;
static qpoint_t s_q[2];
static float s_hist[3][4];
static int s_hist_n;
static spark_t s_sp[MAX_SPARKS];
static int s_spark_n;
static int s_lives, s_level, s_score, s_best, s_percent, s_pattern_id, s_timer;
static uint16_t s_stack[GW * GH];

static const int8_t k_dx[4] = {0, 1, 0, -1};
static const int8_t k_dy[4] = {-1, 0, 1, 0};

static const uint8_t *claim_pattern(int id)
{
  switch (id) {
    case 1: return gl_gray(6);
    case 2: return gl_pat_hatch;
    case 3: return gl_gray(10);
    default: return gl_pat_hatch_r;
  }
}

static bool in_grid(int x, int y)
{
  return (x >= 0) && (x < GW) && (y >= 0) && (y < GH);
}

static bool is_claimed(int x, int y)
{
  return in_grid(x, y) && (s_g[y][x] >= 1U) && (s_g[y][x] <= 4U);
}

static bool open_or_trail(int x, int y)
{
  return in_grid(x, y) && ((s_g[y][x] == CELL_OPEN) || (s_g[y][x] == CELL_TRAIL));
}

/* A claimed cell touching the open field: the lines you can walk on. */
static bool is_edge(int x, int y)
{
  if (!is_claimed(x, y)) {
    return false;
  }
  for (int d = 0; d < 4; ++d) {
    if (open_or_trail(x + k_dx[d], y + k_dy[d])) {
      return true;
    }
  }
  return false;
}

/* ---- Rendering ------------------------------------------------------------ */
static void redraw_background(void)
{
  gl_draw_to_bg(true);
  gl_clear();
  for (int y = 0; y < GH; ++y) {
    for (int x = 0; x < GW; ++x) {
      if (is_claimed(x, y)) {
        int px = OX + (x * CELL);
        int py = OY + (y * CELL);
        if (is_edge(x, y)) {
          gl_fill(px, py, CELL, CELL, gl_pat_black);
        } else {
          gl_fill(px, py, CELL, CELL, claim_pattern(s_g[y][x]));
        }
      }
    }
  }
  gl_draw_to_bg(false);
}

static void draw_hud(void)
{
  char text[32];
  snprintf(text, sizeof(text), "%d%%", s_percent);
  gl_text(OX, 3, text, 1, GL_SET);
  snprintf(text, sizeof(text), "SCORE %d", s_score);
  gl_text_c(3, text, 1, GL_SET);
  for (int i = 0; i < s_lives; ++i) {
    gl_rect(gl_w - 10 - (i * 9), 3, 6, 6, GL_SET);
    gl_pset(gl_w - 8 - (i * 9), 5, GL_SET);
  }
}

static void draw_dynamic(bool marker_blink)
{
  gl_restore_bg();
  draw_hud();
  for (int i = 0; i < s_trail_n; ++i) {
    int x = s_trail[i] % GW;
    int y = s_trail[i] / GW;
    gl_fill(OX + (x * CELL), OY + (y * CELL), CELL, CELL, gl_pat_black);
  }
  /* Qix: the current line plus two older ones for the ribbon effect */
  for (int h = s_hist_n - 1; h >= 0; --h) {
    gl_line((int)s_hist[h][0], (int)s_hist[h][1], (int)s_hist[h][2], (int)s_hist[h][3], GL_SET);
  }
  gl_line((int)s_q[0].x, (int)s_q[0].y, (int)s_q[1].x, (int)s_q[1].y, GL_SET);
  for (int i = 0; i < s_spark_n; ++i) {
    int px = OX + (s_sp[i].x * CELL);
    int py = OY + (s_sp[i].y * CELL);
    gl_fill(px - 1, py - 1, CELL + 2, CELL + 2, gl_pat_white);
    gl_rect(px - 1, py - 1, CELL + 2, CELL + 2, GL_SET);
    gl_pset(px + 1, py + 1, GL_SET);
  }
  int mx = OX + (s_mx * CELL) + 1;
  int my = OY + (s_my * CELL) + 1;
  gl_disc(mx, my, 3, gl_pat_white);
  gl_circle(mx, my, 3, GL_SET);
  if (marker_blink) {
    gl_pset(mx, my, GL_SET);
  }
  gl_line(mx, my, mx + (k_dx[s_dir] * 7), my + (k_dy[s_dir] * 7), GL_SET);
}

/* ---- Level setup ----------------------------------------------------------- */
static int count_claimed_interior(void)
{
  int n = 0;
  for (int y = 1; y < (GH - 1); ++y) {
    for (int x = 1; x < (GW - 1); ++x) {
      if (is_claimed(x, y)) {
        ++n;
      }
    }
  }
  return n;
}

static void spark_place(spark_t *s, int x, int y)
{
  s->x = x;
  s->y = y;
  s->px = x;
  s->py = y;
  s->dir = 1;
}

static void marker_home(void)
{
  s_mx = GW / 2;
  s_my = GH - 1;
  s_dir = 0;
  s_drawing = false;
  s_trail_n = 0;
}

static void qix_reset_entities(void)
{
  float speed = 46.0f + (6.0f * (float)s_level);
  for (int i = 0; i < 2; ++i) {
    s_q[i].x = (float)(OX + (GW * CELL / 2) + (i * 20));
    s_q[i].y = (float)(OY + (GH * CELL / 2) + (i * 10));
    float a = (float)gl_rand_n(628) / 100.0f;
    s_q[i].vx = cosf(a) * speed;
    s_q[i].vy = sinf(a) * speed;
  }
  s_hist_n = 0;
  s_spark_n = 1 + (s_level / 2);
  if (s_spark_n > MAX_SPARKS) {
    s_spark_n = MAX_SPARKS;
  }
  for (int i = 0; i < s_spark_n; ++i) {
    spark_place(&s_sp[i], (i == 0) ? 0 : (GW - 1), (i == 0) ? 0 : (GH - 1));
  }
}

static void level_setup(void)
{
  memset(s_g, 0, sizeof(s_g));
  for (int x = 0; x < GW; ++x) {
    s_g[0][x] = 1U;
    s_g[GH - 1][x] = 1U;
  }
  for (int y = 0; y < GH; ++y) {
    s_g[y][0] = 1U;
    s_g[y][GW - 1] = 1U;
  }
  s_percent = 0;
  s_pattern_id = 1;
  marker_home();
  qix_reset_entities();
  redraw_background();
}

static void qix_start(void)
{
  s_lives = 3;
  s_level = 0;
  s_score = 0;
  level_setup();
  draw_dynamic(false);
  s_state = QS_TITLE;
  gl_banner(34, "QIX", "HOLD BUTTON = MOVE", "WHEEL = TURN");
}

/* ---- Capture --------------------------------------------------------------- */
static int flood_open_from(int sx, int sy)
{
  int sp = 0;
  int n = 0;
  s_stack[sp++] = (uint16_t)((sy * GW) + sx);
  s_g[sy][sx] = CELL_MARK;
  while (sp > 0) {
    int idx = s_stack[--sp];
    int x = idx % GW;
    int y = idx / GW;
    ++n;
    for (int d = 0; d < 4; ++d) {
      int nx = x + k_dx[d];
      int ny = y + k_dy[d];
      if (in_grid(nx, ny) && (s_g[ny][nx] == CELL_OPEN)) {
        s_g[ny][nx] = CELL_MARK;
        s_stack[sp++] = (uint16_t)((ny * GW) + nx);
      }
    }
  }
  return n;
}

static void capture(void)
{
  uint8_t id = (uint8_t)s_pattern_id;
  s_pattern_id = (s_pattern_id % 4) + 1;
  int before = count_claimed_interior();
  for (int i = 0; i < s_trail_n; ++i) {
    s_g[s_trail[i] / GW][s_trail[i] % GW] = id;
  }
  s_trail_n = 0;

  /* the side containing the Qix stays open */
  bool seeded = false;
  for (int q = 0; (q < 2) && !seeded; ++q) {
    int cx = ((int)s_q[q].x - OX) / CELL;
    int cy = ((int)s_q[q].y - OY) / CELL;
    if (in_grid(cx, cy) && (s_g[cy][cx] == CELL_OPEN)) {
      (void)flood_open_from(cx, cy);
      seeded = true;
    }
  }
  for (int y = 0; y < GH; ++y) {
    for (int x = 0; x < GW; ++x) {
      if (s_g[y][x] == CELL_OPEN) {
        s_g[y][x] = seeded ? id : CELL_OPEN;
      } else if (s_g[y][x] == CELL_MARK) {
        s_g[y][x] = CELL_OPEN;
      }
    }
  }
  int after = count_claimed_interior();
  s_percent = (after * 100) / OPEN_TOTAL;
  s_score += (after - before) * 10;
  redraw_background();
}

/* ---- Movement and enemies --------------------------------------------------- */
static bool marker_step(void)
{
  int nx = s_mx + k_dx[s_dir];
  int ny = s_my + k_dy[s_dir];
  if (!in_grid(nx, ny)) {
    return false;
  }
  uint8_t cell = s_g[ny][nx];
  if (!s_drawing) {
    if (cell == CELL_OPEN) {
      s_drawing = true;
      s_g[ny][nx] = CELL_TRAIL;
      s_trail[s_trail_n++] = (uint16_t)((ny * GW) + nx);
    } else if (!is_edge(nx, ny)) {
      return false;
    }
  } else {
    if (cell == CELL_OPEN) {
      if (s_trail_n >= TRAIL_MAX) {
        return false;
      }
      s_g[ny][nx] = CELL_TRAIL;
      s_trail[s_trail_n++] = (uint16_t)((ny * GW) + nx);
    } else if (cell == CELL_TRAIL) {
      return false;
    } else {
      s_mx = nx;
      s_my = ny;
      s_drawing = false;
      capture();
      return true;
    }
  }
  s_mx = nx;
  s_my = ny;
  return true;
}

static void qix_move(void)
{
  float speed2 = 46.0f + (6.0f * (float)s_level);
  for (int i = 0; i < 2; ++i) {
    qpoint_t *p = &s_q[i];
    float nx = p->x + (p->vx * GL_DT);
    float ny = p->y + (p->vy * GL_DT);
    int cx = ((int)nx - OX) / CELL;
    int cy = ((int)p->y - OY) / CELL;
    if (!in_grid(cx, cy) || is_claimed(cx, cy) || ((int)nx < OX)) {
      p->vx = -p->vx;
    } else {
      p->x = nx;
    }
    cx = ((int)p->x - OX) / CELL;
    cy = ((int)ny - OY) / CELL;
    if (!in_grid(cx, cy) || is_claimed(cx, cy) || ((int)ny < OY)) {
      p->vy = -p->vy;
    } else {
      p->y = ny;
    }
    if (gl_rand_n(40) == 0) {                          /* wander */
      float a = (float)gl_rand_n(628) / 100.0f;
      p->vx = cosf(a) * speed2;
      p->vy = sinf(a) * speed2;
    }
  }
  if ((gl_frames % 3U) == 0U) {
    if (s_hist_n < 3) {
      ++s_hist_n;
    }
    for (int h = s_hist_n - 1; h > 0; --h) {
      memcpy(s_hist[h], s_hist[h - 1], sizeof(s_hist[0]));
    }
    s_hist[0][0] = s_q[0].x;
    s_hist[0][1] = s_q[0].y;
    s_hist[0][2] = s_q[1].x;
    s_hist[0][3] = s_q[1].y;
  }
}

static bool qix_touches_trail(void)
{
  if (s_trail_n == 0) {
    return false;
  }
  float dx = s_q[1].x - s_q[0].x;
  float dy = s_q[1].y - s_q[0].y;
  int steps = (int)((fabsf(dx) > fabsf(dy)) ? fabsf(dx) : fabsf(dy)) / 2 + 1;
  for (int i = 0; i <= steps; ++i) {
    float t = (float)i / (float)steps;
    int cx = ((int)(s_q[0].x + (dx * t)) - OX) / CELL;
    int cy = ((int)(s_q[0].y + (dy * t)) - OY) / CELL;
    if (in_grid(cx, cy) && (s_g[cy][cx] == CELL_TRAIL)) {
      return true;
    }
  }
  return false;
}

static void sparks_move(void)
{
  for (int i = 0; i < s_spark_n; ++i) {
    spark_t *s = &s_sp[i];
    if (!is_edge(s->x, s->y)) {                        /* its edge was filled in: respawn on one */
      for (int tries = 0; tries < 400; ++tries) {
        int x = gl_rand_n(GW);
        int y = gl_rand_n(GH);
        if (is_edge(x, y) && ((x != s_mx) || (y != s_my))) {
          spark_place(s, x, y);
          break;
        }
      }
      continue;
    }
    /* wall-follower: prefer left, then straight, then right; back only at a dead end.
       Now and then it tries straight first so the sparks don't all circle the same way. */
    int best = -1;
    int first = (gl_rand_n(4) == 0) ? 0 : 3;
    for (int k = 0; (k < 3) && (best < 0); ++k) {
      int d = (s->dir + first + k) & 3;
      int nx = s->x + k_dx[d];
      int ny = s->y + k_dy[d];
      if (is_edge(nx, ny) && !((nx == s->px) && (ny == s->py))) {
        best = d;
      }
    }
    if (best < 0) {
      int d = (s->dir + 2) & 3;
      if (is_edge(s->x + k_dx[d], s->y + k_dy[d])) {
        best = d;
      }
    }
    if (best >= 0) {
      s->px = s->x;
      s->py = s->y;
      s->x += k_dx[best];
      s->y += k_dy[best];
      s->dir = best;
    }
  }
}

static bool sparks_hit_marker(void)
{
  for (int i = 0; i < s_spark_n; ++i) {
    if ((s_sp[i].x == s_mx) && (s_sp[i].y == s_my)) {
      return true;
    }
  }
  return false;
}

static void lose_life(void)
{
  for (int i = 0; i < s_trail_n; ++i) {
    s_g[s_trail[i] / GW][s_trail[i] % GW] = CELL_OPEN;
  }
  s_trail_n = 0;
  --s_lives;
  s_timer = 0;
  s_state = QS_DEAD;
  draw_dynamic(true);
  int mx = OX + (s_mx * CELL) + 1;
  int my = OY + (s_my * CELL) + 1;
  gl_circle(mx, my, 6, GL_SET);
  gl_circle(mx, my, 10, GL_SET);
  if (s_lives <= 0) {
    if (s_score > s_best) {
      s_best = s_score;
    }
  }
}

static void qix_frame(const gl_input_t *in)
{
  char text[32];
  switch (s_state) {
    case QS_TITLE:
      if (GL_PRESS(in)) {
        s_state = QS_PLAY;
        draw_dynamic(false);
      } else {
        gl_idle();
      }
      return;
    case QS_DEAD:
      if (++s_timer > GL_FRAMES(1100)) {
        if (s_lives <= 0) {
          s_state = QS_OVER;
          s_timer = 0;
          snprintf(text, sizeof(text), "SCORE %d  BEST %d", s_score, s_best);
          gl_banner(26, "GAME OVER", text, "CLICK = AGAIN");
        } else {
          marker_home();
          qix_reset_entities();
          s_state = QS_PLAY;
          draw_dynamic(false);
        }
      } else {
        gl_idle();
      }
      return;
    case QS_LEVEL:
      if (GL_CLICK(in)) {
        ++s_level;
        level_setup();
        s_state = QS_PLAY;
        draw_dynamic(false);
      } else {
        gl_idle();
      }
      return;
    case QS_OVER:
      ++s_timer;
      if (GL_CLICK(in) && (s_timer > GL_FRAMES(600))) {
        qix_start();
        s_state = QS_PLAY;
        draw_dynamic(false);
      } else {
        gl_idle();
      }
      return;
    default:
      break;
  }

  gl_exit_block();
  if (in->left_press)  { s_dir = (s_dir + 3) & 3; }
  if (in->right_press) { s_dir = (s_dir + 1) & 3; }
  if (GL_ACT(in)) {
    (void)marker_step();
  }
  qix_move();
  if ((gl_frames & 1U) == 0U) {
    sparks_move();
  }
  if (qix_touches_trail() || sparks_hit_marker()) {
    lose_life();
    return;
  }
  if (s_percent >= WIN_PERCENT) {
    s_score += 1000 * (s_level + 1);
    if (s_score > s_best) {
      s_best = s_score;
    }
    s_state = QS_LEVEL;
    s_timer = 0;
    draw_dynamic(false);
    snprintf(text, sizeof(text), "SCORE %d", s_score);
    gl_banner(30, "LEVEL CLEAR", text, "CLICK = NEXT");
    return;
  }
  draw_dynamic((gl_frames & 4U) != 0U);
}

const gl_game_t game_qix = { "QIX", GL_LANDSCAPE, qix_start, qix_frame };

#endif /* GAME_ENABLE_QIX */
