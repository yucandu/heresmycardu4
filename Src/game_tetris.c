/*
 * game_tetris.c - Tetris (portrait: turn the clock 90 deg clockwise)
 *
 *   wheel left/right   move (hold = auto-repeat)
 *   button, short tap  rotate
 *   button, hold       soft drop
 *   game over screen:  click = again, hold 1 s = leave
 *
 * Every piece type has its own dither pattern inside a 1 px outline, so the
 * seven shapes stay distinguishable on a 1-bit panel. The scene is only
 * redrawn when something changed, and unchanged frames are never sent to the
 * panel, so a piece resting between gravity ticks costs next to nothing.
 */
#include "clock_port_gl.h"
#include "clock_port_games_config.h"

#if GAME_ENABLE_TETRIS


#define BOARD_W         10
#define BOARD_H         20
#define CELL            10
#define BOARD_X         11
#define BOARD_Y         46
#define TAP_MAX_FRAMES  6          /* button released within this = rotate */

typedef enum { TS_PLAY = 0, TS_CLEAR, TS_OVER } tetris_state_t;

static uint8_t s_board[BOARD_H][BOARD_W];     /* 0 empty, 1..7 piece type + 1 */
static tetris_state_t s_state;
static int s_type, s_rot, s_px, s_py, s_next;
static uint8_t s_bag[7];
static int s_bag_pos;
static int s_score, s_lines, s_level, s_best;
static int s_fall_count, s_clear_count;
static uint32_t s_clear_mask;
static gl_rep_t s_rep_l, s_rep_r;
static bool s_dirty;
static bool s_over_drawn;

/* Cells of the pieces in their spawn rotation, inside an n x n box. */
static const int8_t k_cells[7][4][2] = {
  {{0, 1}, {1, 1}, {2, 1}, {3, 1}},    /* I (4x4) */
  {{1, 0}, {2, 0}, {1, 1}, {2, 1}},    /* O (4x4, never rotates) */
  {{1, 0}, {0, 1}, {1, 1}, {2, 1}},    /* T */
  {{1, 0}, {2, 0}, {0, 1}, {1, 1}},    /* S */
  {{0, 0}, {1, 0}, {1, 1}, {2, 1}},    /* Z */
  {{0, 0}, {0, 1}, {1, 1}, {2, 1}},    /* J */
  {{2, 0}, {0, 1}, {1, 1}, {2, 1}}     /* L */
};

static void piece_cells(int type, int rot, int out[4][2])
{
  int n = (type == 0) ? 4 : 3;
  for (int i = 0; i < 4; ++i) {
    int x = k_cells[type][i][0];
    int y = k_cells[type][i][1];
    if (type != 1) {
      for (int r = 0; r < (rot & 3); ++r) {
        int nx = (n - 1) - y;
        int ny = x;
        x = nx;
        y = ny;
      }
    }
    out[i][0] = x;
    out[i][1] = y;
  }
}

static bool fits(int type, int rot, int px, int py)
{
  int c[4][2];
  piece_cells(type, rot, c);
  for (int i = 0; i < 4; ++i) {
    int x = px + c[i][0];
    int y = py + c[i][1];
    if ((x < 0) || (x >= BOARD_W) || (y >= BOARD_H)) {
      return false;
    }
    if ((y >= 0) && (s_board[y][x] != 0U)) {
      return false;
    }
  }
  return true;
}

static int bag_next(void)
{
  if (s_bag_pos >= 7) {
    for (int i = 0; i < 7; ++i) {
      s_bag[i] = (uint8_t)i;
    }
    for (int i = 6; i > 0; --i) {
      int j = gl_rand_n(i + 1);
      uint8_t t = s_bag[i];
      s_bag[i] = s_bag[j];
      s_bag[j] = t;
    }
    s_bag_pos = 0;
  }
  return s_bag[s_bag_pos++];
}

static int fall_frames(void)
{
  int ms = 820 - (s_level * 70);
  if (ms < 90) {
    ms = 90;
  }
  return GL_FRAMES(ms);
}

static void spawn(void)
{
  s_type = s_next;
  s_next = bag_next();
  s_rot = 0;
  s_px = 3;
  s_py = (s_type == 0) ? -1 : 0;
  s_fall_count = 0;
  if (!fits(s_type, s_rot, s_px, s_py)) {
    s_state = TS_OVER;
    s_over_drawn = false;
    if (s_score > s_best) {
      s_best = s_score;
    }
  }
  s_dirty = true;
}

/* ---- Drawing -------------------------------------------------------------- */
static const uint8_t *piece_pattern(int id)       /* id 1..7 */
{
  switch (id) {
    case 1: return gl_pat_black;      /* I */
    case 2: return gl_gray(10);       /* O */
    case 3: return gl_pat_hatch;      /* T */
    case 4: return gl_pat_check;      /* S */
    case 5: return gl_pat_hlines;     /* Z */
    case 6: return gl_gray(5);        /* J */
    default: return gl_pat_vlines;    /* L */
  }
}

static void draw_cell(int x, int y, int size, int id)
{
  gl_fill(x, y, size, size, piece_pattern(id));
  gl_rect(x, y, size, size, GL_SET);
  if (size >= CELL) {
    gl_hline(x + 1, y + 1, size - 2, GL_CLR);                /* light bevel */
  }
}

static void draw_playfield_frame(void)
{
  gl_fill(BOARD_X - 5, BOARD_Y - 5, (BOARD_W * CELL) + 10, (BOARD_H * CELL) + 10, gl_gray(8));
  gl_fill(BOARD_X, BOARD_Y, BOARD_W * CELL, BOARD_H * CELL, gl_pat_white);
  gl_rect(BOARD_X - 1, BOARD_Y - 1, (BOARD_W * CELL) + 2, (BOARD_H * CELL) + 2, GL_SET);
  gl_rect(BOARD_X - 5, BOARD_Y - 5, (BOARD_W * CELL) + 10, (BOARD_H * CELL) + 10, GL_SET);
  /* faint grid dots in the well */
  for (int y = 1; y < BOARD_H; ++y) {
    for (int x = 1; x < BOARD_W; ++x) {
      gl_pset(BOARD_X + (x * CELL), BOARD_Y + (y * CELL), GL_SET);
    }
  }
}

static void draw_hud(void)
{
  char text[24];
  gl_text(3, 3, "SCORE", 1, GL_SET);
  snprintf(text, sizeof(text), "%d", s_score);
  gl_text(3, 13, text, 2, GL_SET);
  snprintf(text, sizeof(text), "L%d  %d LN", s_level + 1, s_lines);
  gl_text(3, 32, text, 1, GL_SET);

  gl_rect(80, 2, 40, 38, GL_SET);
  gl_text(83, 4, "NEXT", 1, GL_SET);
  int c[4][2];
  piece_cells(s_next, 0, c);
  int minx = 9;
  int maxx = 0;
  for (int i = 0; i < 4; ++i) {
    minx = (c[i][0] < minx) ? c[i][0] : minx;
    maxx = (c[i][0] > maxx) ? c[i][0] : maxx;
  }
  int ox = 80 + ((40 - ((maxx - minx + 1) * 7)) / 2) - (minx * 7);
  for (int i = 0; i < 4; ++i) {
    draw_cell(ox + (c[i][0] * 7), 17 + (c[i][1] * 7), 7, s_next + 1);
  }
}

static void draw_scene(void)
{
  gl_clear();
  draw_hud();
  draw_playfield_frame();
  for (int y = 0; y < BOARD_H; ++y) {
    bool flash = (s_state == TS_CLEAR) && ((s_clear_mask & (1UL << y)) != 0U);
    for (int x = 0; x < BOARD_W; ++x) {
      if (s_board[y][x] != 0U) {
        if (flash) {
          if (((s_clear_count >> 1) & 1) == 0) {
            gl_fill(BOARD_X + (x * CELL), BOARD_Y + (y * CELL), CELL, CELL, gl_pat_black);
          } else {
            gl_fill(BOARD_X + (x * CELL), BOARD_Y + (y * CELL), CELL, CELL, gl_pat_white);
          }
        } else {
          draw_cell(BOARD_X + (x * CELL), BOARD_Y + (y * CELL), CELL, s_board[y][x]);
        }
      }
    }
  }
  if (s_state == TS_PLAY) {
    /* ghost: dotted outline where the piece would land */
    int gy = s_py;
    while (fits(s_type, s_rot, s_px, gy + 1)) {
      ++gy;
    }
    int c[4][2];
    piece_cells(s_type, s_rot, c);
    if (gy != s_py) {
      for (int i = 0; i < 4; ++i) {
        int x = BOARD_X + ((s_px + c[i][0]) * CELL);
        int y = BOARD_Y + ((gy + c[i][1]) * CELL);
        gl_fill(x + 1, y + 1, CELL - 2, CELL - 2, gl_gray(2));
      }
    }
    for (int i = 0; i < 4; ++i) {
      int y = s_py + c[i][1];
      if (y >= 0) {
        draw_cell(BOARD_X + ((s_px + c[i][0]) * CELL), BOARD_Y + (y * CELL), CELL, s_type + 1);
      }
    }
  }
}

/* ---- Rules ---------------------------------------------------------------- */
static void lock_piece(void)
{
  int c[4][2];
  piece_cells(s_type, s_rot, c);
  for (int i = 0; i < 4; ++i) {
    int x = s_px + c[i][0];
    int y = s_py + c[i][1];
    if ((y >= 0) && (y < BOARD_H) && (x >= 0) && (x < BOARD_W)) {
      s_board[y][x] = (uint8_t)(s_type + 1);
    }
  }
  s_clear_mask = 0U;
  int full = 0;
  for (int y = 0; y < BOARD_H; ++y) {
    bool row_full = true;
    for (int x = 0; x < BOARD_W; ++x) {
      if (s_board[y][x] == 0U) {
        row_full = false;
        break;
      }
    }
    if (row_full) {
      s_clear_mask |= (1UL << y);
      ++full;
    }
  }
  if (full > 0) {
    static const int k_points[5] = {0, 100, 300, 500, 800};
    s_score += k_points[full] * (s_level + 1);
    s_lines += full;
    s_level = s_lines / 10;
    s_state = TS_CLEAR;
    s_clear_count = 0;
  } else {
    spawn();
  }
  s_dirty = true;
}

static void remove_rows(void)
{
  int dst = BOARD_H - 1;
  for (int src = BOARD_H - 1; src >= 0; --src) {
    if ((s_clear_mask & (1UL << src)) == 0U) {
      if (dst != src) {
        memcpy(s_board[dst], s_board[src], BOARD_W);
      }
      --dst;
    }
  }
  while (dst >= 0) {
    memset(s_board[dst], 0, BOARD_W);
    --dst;
  }
  s_clear_mask = 0U;
}

static bool try_move(int dx)
{
  if (fits(s_type, s_rot, s_px + dx, s_py)) {
    s_px += dx;
    s_dirty = true;
    return true;
  }
  return false;
}

static void try_rotate(void)
{
  if (s_type == 1) {
    return;
  }
  int rot = (s_rot + 1) & 3;
  static const int8_t k_kicks[5] = {0, -1, 1, -2, 2};
  for (int i = 0; i < 5; ++i) {
    if (fits(s_type, rot, s_px + k_kicks[i], s_py)) {
      s_rot = rot;
      s_px += k_kicks[i];
      s_dirty = true;
      return;
    }
    if (fits(s_type, rot, s_px + k_kicks[i], s_py - 1)) {     /* floor kick */
      s_rot = rot;
      s_px += k_kicks[i];
      --s_py;
      s_dirty = true;
      return;
    }
  }
}

static void tetris_start(void)
{
  memset(s_board, 0, sizeof(s_board));
  s_score = 0;
  s_lines = 0;
  s_level = 0;
  s_bag_pos = 7;
  s_next = bag_next();
  s_state = TS_PLAY;
  s_clear_mask = 0U;
  memset(&s_rep_l, 0, sizeof(s_rep_l));
  memset(&s_rep_r, 0, sizeof(s_rep_r));
  spawn();
  draw_scene();
  s_dirty = false;
}

static void tetris_frame(const gl_input_t *in)
{
  if (s_state == TS_PLAY) {
    gl_exit_block();
    if (gl_rep(&s_rep_l, in->left, (uint8_t)GL_FRAMES(200), (uint8_t)GL_FRAMES(60))) {
      (void)try_move(-1);
    }
    if (gl_rep(&s_rep_r, in->right, (uint8_t)GL_FRAMES(200), (uint8_t)GL_FRAMES(60))) {
      (void)try_move(1);
    }
    if (in->btn_a_press || ((in->released_after > 0U) && (in->released_after <= TAP_MAX_FRAMES))) {
      try_rotate();
    }
    bool soft = in->button && (in->held > TAP_MAX_FRAMES);
    ++s_fall_count;
    int limit = soft ? 2 : fall_frames();
    if (s_fall_count >= limit) {
      s_fall_count = 0;
      if (fits(s_type, s_rot, s_px, s_py + 1)) {
        ++s_py;
        if (soft) {
          ++s_score;
        }
        s_dirty = true;
      } else {
        lock_piece();
      }
    }
  } else if (s_state == TS_CLEAR) {
    gl_exit_block();
    ++s_clear_count;
    s_dirty = true;
    if (s_clear_count >= GL_FRAMES(400)) {
      remove_rows();
      s_state = TS_PLAY;
      spawn();
    }
  } else {
    if (!s_over_drawn) {
      draw_scene();
      gl_fill(6, 96, 110, 66, gl_pat_white);
      gl_rect(6, 96, 110, 66, GL_SET);
      gl_rect(8, 98, 106, 62, GL_SET);
      char text[20];
      gl_text_c(103, "GAME OVER", 1, GL_SET);
      snprintf(text, sizeof(text), "SCORE %d", s_score);
      gl_text_c(117, text, 1, GL_SET);
      snprintf(text, sizeof(text), "BEST %d", s_best);
      gl_text_c(129, text, 1, GL_SET);
      gl_text_c(143, "CLICK=AGAIN", 1, GL_SET);
      s_over_drawn = true;
      s_dirty = false;
      return;
    }
    if (GL_CLICK(in)) {
      tetris_start();
    } else {
      gl_idle();
    }
    return;
  }
  if (s_dirty) {
    draw_scene();
    s_dirty = false;
  }
}

const gl_game_t game_tetris = { "TETRIS", GL_PORTRAIT, tetris_start, tetris_frame };

#endif /* GAME_ENABLE_TETRIS */
