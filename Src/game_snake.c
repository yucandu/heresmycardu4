/*
 * game_snake.c - Snake (landscape, no need to turn the clock)
 *
 *   wheel left / right   turn the snake left / right (relative to its heading,
 *                        so it works with only two directional inputs)
 *   walls and your own tail are deadly
 *
 * The game only moves on a "tick" (every 3-6 frames), and the screen is only
 * redrawn when something changes, so most frames cost just the input poll.
 */
#include "clock_port_gl.h"
#include "clock_port_games_config.h"

#if GAME_ENABLE_SNAKE


#define COLS        41
#define ROWS        18
#define CELL        6
#define FIELD_X     2
#define FIELD_Y     12
#define MAX_LEN     (COLS * ROWS)

typedef enum { SS_TITLE = 0, SS_PLAY, SS_OVER } snake_state_t;

static snake_state_t s_state;
static uint16_t s_body[MAX_LEN];       /* ring buffer of cell indices (y * COLS + x) */
static uint8_t  s_occ[ROWS][COLS];
static int s_head, s_len, s_dir;
static int s_turn_q[2], s_turn_n;
static int s_food, s_bonus, s_bonus_left, s_foods_eaten;
static int s_score, s_best, s_tick_count, s_blink;
static int s_grow;
static bool s_dirty;
static int s_over_timer;

static const int8_t k_dx[4] = {0, 1, 0, -1};
static const int8_t k_dy[4] = {-1, 0, 1, 0};

static int cell_x(int idx) { return idx % COLS; }
static int cell_y(int idx) { return idx / COLS; }

static int tick_frames(void)
{
  int ms = 150 - (s_len * 2);
  if (ms < 70) {
    ms = 70;
  }
  return GL_FRAMES(ms);
}

static void draw_background(void)
{
  gl_draw_to_bg(true);
  gl_clear();
  gl_rect(FIELD_X - 1, FIELD_Y - 1, (COLS * CELL) + 2, (ROWS * CELL) + 2, GL_SET);
  gl_rect(FIELD_X - 2, FIELD_Y - 2, (COLS * CELL) + 4, (ROWS * CELL) + 4, GL_SET);
  for (int y = 0; y < ROWS; ++y) {                 /* faint dots: one per cell centre */
    for (int x = 0; x < COLS; ++x) {
      gl_pset(FIELD_X + (x * CELL) + 3, FIELD_Y + (y * CELL) + 3, GL_SET);
    }
  }
  gl_draw_to_bg(false);
}

static int random_free_cell(void)
{
  for (int tries = 0; tries < 200; ++tries) {
    int x = gl_rand_n(COLS);
    int y = gl_rand_n(ROWS);
    if (s_occ[y][x] == 0U) {
      return (y * COLS) + x;
    }
  }
  for (int i = 0; i < MAX_LEN; ++i) {
    if (s_occ[cell_y(i)][cell_x(i)] == 0U) {
      return i;
    }
  }
  return 0;
}

static void draw_cell_body(int idx, bool head)
{
  int px = FIELD_X + (cell_x(idx) * CELL);
  int py = FIELD_Y + (cell_y(idx) * CELL);
  if (head) {
    gl_fill(px, py, CELL, CELL, gl_pat_black);
    int ex = px + 2 + (k_dx[s_dir] > 0 ? 1 : 0);
    int ey = py + 2 + (k_dy[s_dir] > 0 ? 1 : 0);
    gl_pset(ex, ey, GL_CLR);
    gl_pset(ex + ((k_dy[s_dir] != 0) ? 2 : 0), ey + ((k_dx[s_dir] != 0) ? 2 : 0), GL_CLR);
  } else {
    gl_fill(px + 1, py + 1, CELL - 2, CELL - 2, gl_gray(9));
    gl_rect(px + 1, py + 1, CELL - 2, CELL - 2, GL_SET);
  }
}

static void draw_scene(void)
{
  gl_restore_bg();
  char text[24];
  snprintf(text, sizeof(text), "SCORE %d", s_score);
  gl_text(FIELD_X, 2, text, 1, GL_SET);
  snprintf(text, sizeof(text), "BEST %d", s_best);
  gl_text(gl_w - gl_text_w(text, 1) - 2, 2, text, 1, GL_SET);

  for (int i = 0; i < s_len; ++i) {
    int idx = s_body[(s_head - i + MAX_LEN) % MAX_LEN];
    draw_cell_body(idx, i == 0);
  }
  int fx = FIELD_X + (cell_x(s_food) * CELL);
  int fy = FIELD_Y + (cell_y(s_food) * CELL);
  gl_disc(fx + 2, fy + 2, 2, gl_pat_black);
  gl_pset(fx + 2, fy - 1, GL_SET);                       /* stalk */
  if (s_bonus >= 0) {
    int bx = FIELD_X + (cell_x(s_bonus) * CELL);
    int by = FIELD_Y + (cell_y(s_bonus) * CELL);
    if (((s_blink >> 1) & 1) == 0) {
      gl_rect(bx - 1, by - 1, CELL + 2, CELL + 2, GL_SET);
      gl_fill(bx + 1, by + 1, CELL - 2, CELL - 2, gl_pat_black);
    } else {
      gl_rect(bx - 1, by - 1, CELL + 2, CELL + 2, GL_SET);
    }
  }
}

static void snake_start(void)
{
  memset(s_occ, 0, sizeof(s_occ));
  s_len = 3;
  s_head = 2;
  s_dir = 1;
  s_turn_n = 0;
  s_score = 0;
  s_grow = 0;
  s_foods_eaten = 0;
  s_bonus = -1;
  s_blink = 0;
  s_tick_count = 0;
  for (int i = 0; i < 3; ++i) {
    int idx = (ROWS / 2 * COLS) + 10 + i;
    s_body[i] = (uint16_t)idx;
    s_occ[cell_y(idx)][cell_x(idx)] = 1U;
  }
  s_food = random_free_cell();
  draw_background();
  draw_scene();
  s_state = SS_TITLE;
  gl_banner(34, "SNAKE", "WHEEL = TURN", "CLICK TO START");
  s_dirty = false;
}

static void snake_die(void)
{
  s_state = SS_OVER;
  s_over_timer = 0;
  if (s_score > s_best) {
    s_best = s_score;
  }
  draw_scene();
  char text[24];
  snprintf(text, sizeof(text), "SCORE %d", s_score);
  gl_banner(30, "GAME OVER", text, "CLICK = AGAIN");
}

static void tick(void)
{
  if (s_turn_n > 0) {
    s_dir = (s_dir + s_turn_q[0] + 4) & 3;
    s_turn_q[0] = s_turn_q[1];
    --s_turn_n;
  }
  int hidx = s_body[s_head];
  int nx = cell_x(hidx) + k_dx[s_dir];
  int ny = cell_y(hidx) + k_dy[s_dir];
  if ((nx < 0) || (nx >= COLS) || (ny < 0) || (ny >= ROWS)) {
    snake_die();
    return;
  }
  int tail_idx = s_body[(s_head - s_len + 1 + MAX_LEN) % MAX_LEN];
  bool growing = (s_grow > 0);
  if (s_occ[ny][nx] != 0U && !(!growing && ((ny * COLS) + nx) == tail_idx)) {
    snake_die();
    return;
  }
  if (!growing) {
    s_occ[cell_y(tail_idx)][cell_x(tail_idx)] = 0U;
  } else {
    --s_grow;
    ++s_len;
  }
  s_head = (s_head + 1) % MAX_LEN;
  int nidx = (ny * COLS) + nx;
  s_body[s_head] = (uint16_t)nidx;
  s_occ[ny][nx] = 1U;

  if (nidx == s_food) {
    s_score += 10;
    s_grow += 2;
    ++s_foods_eaten;
    s_food = random_free_cell();
    if (((s_foods_eaten % 5) == 0) && (s_bonus < 0)) {
      s_bonus = random_free_cell();
      s_bonus_left = 45;
    }
  } else if (nidx == s_bonus) {
    s_score += 50;
    s_bonus = -1;
  }
  if (s_bonus >= 0) {
    if (--s_bonus_left <= 0) {
      s_bonus = -1;
    }
  }
}

static void snake_frame(const gl_input_t *in)
{
  if (s_state == SS_TITLE) {
    if (GL_PRESS(in)) {
      s_state = SS_PLAY;
      draw_scene();
    } else {
      gl_idle();
    }
    return;
  }
  if (s_state == SS_OVER) {
    ++s_over_timer;
    if (GL_CLICK(in) && (s_over_timer > GL_FRAMES(600))) {
      snake_start();
      s_state = SS_PLAY;
      draw_scene();
    } else {
      gl_idle();
    }
    return;
  }

  /* playing */
  if (in->left_press && (s_turn_n < 2)) {
    s_turn_q[s_turn_n++] = -1;
  }
  if (in->right_press && (s_turn_n < 2)) {
    s_turn_q[s_turn_n++] = 1;
  }
  ++s_blink;
  if ((s_bonus >= 0) && ((s_blink & 1) == 0)) {
    s_dirty = true;
  }
  if (++s_tick_count >= tick_frames()) {
    s_tick_count = 0;
    tick();
    s_dirty = true;
  }
  if ((s_state == SS_PLAY) && s_dirty) {
    draw_scene();
    s_dirty = false;
  }
}

const gl_game_t game_snake = { "SNAKE", GL_LANDSCAPE, snake_start, snake_frame };

#endif /* GAME_ENABLE_SNAKE */
