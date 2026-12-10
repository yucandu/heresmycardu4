/*
 * clock_port_games.c - the "Games" menu: a list of every game that is enabled in
 * clock_port_games_config.h, drawn by the same engine the games use.
 *
 *   wheel left / right (either switch)   move the selection
 *   click or BTN_A                       play
 *   hold the push button 1 s             back to the main menu
 *   a game's own hold-to-exit            back to this list
 *
 * The panel stays in High Power Mode with TE sync while you move between this
 * list and the games (no re-init), except for Breakout, which has its own loop
 * and panel setup: the list hands the panel over and takes it back afterwards.
 * Tall icon = portrait game (turn the clock 90 deg clockwise); wide icon = plays
 * in the normal clock orientation.
 */
#include "clock_port_gl.h"
#include "clock_port_games_config.h"

#if GAME_ENABLE_COPTER
extern const gl_game_t game_copter;
#endif
#if GAME_ENABLE_TETRIS
extern const gl_game_t game_tetris;
#endif
#if GAME_ENABLE_SNAKE
extern const gl_game_t game_snake;
#endif
#if GAME_ENABLE_ASTEROIDS
extern const gl_game_t game_asteroids;
#endif
#if GAME_ENABLE_LANDER
extern const gl_game_t game_lander;
#endif
#if GAME_ENABLE_PONG
extern const gl_game_t game_pong;
#endif
#if GAME_ENABLE_QIX
extern const gl_game_t game_qix;
#endif
#if GAME_ENABLE_INVADERS
extern const gl_game_t game_invaders;
#endif
#if GAME_ENABLE_HOPPER
extern const gl_game_t game_hopper;
#endif
#if GAME_ENABLE_DINO
extern const gl_game_t game_dino;
#endif

typedef struct {
  const char *name;
  const gl_game_t *game;          /* NULL = Breakout (its own loop) */
  gl_orient_t orient;
} entry_t;

static const entry_t k_entries[] = {
#if GAME_ENABLE_BREAKOUT
  {"BREAKOUT", NULL, GL_PORTRAIT},
#endif
#if GAME_ENABLE_DINO
  {"DINO", &game_dino, GL_LANDSCAPE},
#endif
#if GAME_ENABLE_COPTER
  {"COPTER", &game_copter, GL_LANDSCAPE},
#endif
#if GAME_ENABLE_SNAKE
  {"SNAKE", &game_snake, GL_LANDSCAPE},
#endif
#if GAME_ENABLE_ASTEROIDS
  {"ASTEROIDS", &game_asteroids, GL_LANDSCAPE},
#endif
#if GAME_ENABLE_QIX
  {"QIX", &game_qix, GL_LANDSCAPE},
#endif
#if GAME_ENABLE_TETRIS
  {"TETRIS", &game_tetris, GL_PORTRAIT},
#endif
#if GAME_ENABLE_PONG
  {"PONG", &game_pong, GL_PORTRAIT},
#endif
#if GAME_ENABLE_INVADERS
  {"INVADERS", &game_invaders, GL_PORTRAIT},
#endif
#if GAME_ENABLE_LANDER
  {"LANDER", &game_lander, GL_PORTRAIT},
#endif
#if GAME_ENABLE_HOPPER
  {"HOPPER", &game_hopper, GL_PORTRAIT},
#endif
  {NULL, NULL, GL_PORTRAIT}       /* keeps the array non-empty if every game is switched off */
};
#define ENTRY_COUNT   ((int)(sizeof(k_entries) / sizeof(k_entries[0])) - 1)

#define ENTRY_MOD     (ENTRY_COUNT > 0 ? ENTRY_COUNT : 1)    /* avoids a divide-by-zero warning when every game is off */
#define ROW_H         17
#define ROWS_SHOWN    6
#define LIST_Y        17

static int s_sel;
static int s_top;
static int s_chosen;
static gl_rep_t s_rep_l, s_rep_r;

extern game_exit_t game_run(void);      /* Breakout, clock_port_game.c */

static void list_draw(void)
{
  gl_clear();
  gl_fill(0, 0, gl_w, 14, gl_pat_black);
  gl_text(4, 3, "GAMES", 1, GL_CLR);
  gl_text(gl_w - gl_text_w("CLICK=PLAY  HOLD=BACK", 1) - 4, 3, "CLICK=PLAY  HOLD=BACK", 1, GL_CLR);

  for (int i = 0; i < ROWS_SHOWN; ++i) {
    int idx = s_top + i;
    if (idx >= ENTRY_COUNT) {
      break;
    }
    int y = LIST_Y + (i * ROW_H);
    bool sel = (idx == s_sel);
    if (sel) {
      gl_fill(2, y - 1, gl_w - 12, ROW_H - 1, gl_pat_black);
    }
    gl_text(10, y + 1, k_entries[idx].name, 2, sel ? GL_CLR : GL_SET);
    /* orientation icon: tall = turn the clock, wide = leave it */
    bool tall = (k_entries[idx].orient == GL_PORTRAIT);
    int iw = tall ? 7 : 12;
    int ih = tall ? 12 : 7;
    int ix = gl_w - 34 + ((12 - iw) / 2);
    int iy = y + ((ROW_H - 1 - ih) / 2) - 1;
    gl_rect(ix, iy, iw, ih, sel ? GL_CLR : GL_SET);
    if (tall) {
      gl_hline(ix + 2, iy + 2, iw - 4, sel ? GL_CLR : GL_SET);
    }
  }
  /* scroll bar */
  gl_fill(gl_w - 6, LIST_Y - 1, 4, (ROWS_SHOWN * ROW_H) - 1, gl_gray(4));
  if (ENTRY_COUNT > ROWS_SHOWN) {
    int track = (ROWS_SHOWN * ROW_H) - 1;
    int h = (track * ROWS_SHOWN) / ENTRY_MOD;
    int y = LIST_Y - 1 + ((track - h) * s_top) / (ENTRY_MOD - ROWS_SHOWN);
    gl_fill(gl_w - 6, y, 4, h, gl_pat_black);
  }
}

static void list_start(void)
{
  if (s_sel >= ENTRY_COUNT) {
    s_sel = 0;
  }
  s_chosen = -1;
  memset(&s_rep_l, 0, sizeof(s_rep_l));
  memset(&s_rep_r, 0, sizeof(s_rep_r));
  list_draw();
}

static void list_frame(const gl_input_t *in)
{
  if (ENTRY_COUNT == 0) {
    gl_quit();
    return;
  }
  bool moved = false;
  if (gl_rep(&s_rep_l, in->left, (uint8_t)GL_FRAMES(350), (uint8_t)GL_FRAMES(120))) {
    s_sel = (s_sel + ENTRY_MOD - 1) % ENTRY_MOD;
    moved = true;
  }
  if (gl_rep(&s_rep_r, in->right, (uint8_t)GL_FRAMES(350), (uint8_t)GL_FRAMES(120))) {
    s_sel = (s_sel + 1) % ENTRY_MOD;
    moved = true;
  }
  if (moved) {
    if (s_sel < s_top) {
      s_top = s_sel;
    }
    if (s_sel >= (s_top + ROWS_SHOWN)) {
      s_top = s_sel - ROWS_SHOWN + 1;
    }
    list_draw();
  }
  if (GL_CLICK(in)) {
    s_chosen = s_sel;
    gl_quit();
  }
}

static const gl_game_t k_list = { "GAMES", GL_LANDSCAPE, list_start, list_frame };

/* Called from the main menu. Returns GAME_EXIT_IDLE if the inactivity timer ended
   the session (the caller goes back to the clock face), GAME_EXIT_MENU otherwise.
   The panel is back in low-power mode when this returns. */
game_exit_t games_run(void)
{
  game_exit_t result = GAME_EXIT_MENU;
  gl_session_begin();
  for (;;) {
    result = gl_run(&k_list);
    if ((result == GAME_EXIT_IDLE) || (s_chosen < 0)) {
      break;
    }
    const entry_t *e = &k_entries[s_chosen];
    if (e->game == NULL) {
#if GAME_ENABLE_BREAKOUT
      gl_session_end();                    /* Breakout sets the panel up itself */
      result = game_run();
      if (result == GAME_EXIT_IDLE) {
        return result;                     /* its own exit already restored the panel */
      }
      gl_session_begin();
      continue;
#endif
    }
    result = gl_run(e->game);
    if (result == GAME_EXIT_IDLE) {
      break;
    }
  }
  gl_session_end();
  return result;
}
