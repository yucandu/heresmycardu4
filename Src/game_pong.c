/*
 * game_pong.c - Pong against the clock (portrait: turn the clock 90 deg clockwise)
 *
 *   wheel hard / slight   move your paddle: hard = fast (speeds up when held), slight = slow and precise
 *   click                serve
 *   first to 7 wins; the computer paddle gets a little better every point you score
 *
 * Net, borders and the score digits' backdrop live in the background layer.
 * The ball leaves a short trail of shrinking dithered dots.
 */
#include "clock_port_gl.h"
#include "clock_port_games_config.h"

#if GAME_ENABLE_PONG


#define FIELD_W         122
#define FIELD_H         250
#define PADDLE_W        28
#define PADDLE_H        5
#define PLAYER_Y        238
#define AI_Y            7
#define BALL_R          2
#define WIN_SCORE       7
#define TRAIL_N         4

typedef enum { PS_TITLE = 0, PS_SERVE, PS_PLAY, PS_POINT, PS_OVER } pong_state_t;

static pong_state_t s_state;
static float s_px, s_ax;                  /* paddle left edges */
static float s_bx, s_by, s_vx, s_vy;
static float s_tx[TRAIL_N], s_ty[TRAIL_N];
static int s_player, s_ai;
static bool s_player_serves;
static int s_timer, s_hold, s_rally;
static float s_ai_target, s_ai_speed;

static void draw_background(void)
{
  gl_draw_to_bg(true);
  gl_clear();
  gl_rect(0, 0, FIELD_W, FIELD_H, GL_SET);
  for (int x = 4; x < (FIELD_W - 4); x += 6) {                /* net */
    gl_fill(x, 124, 3, 2, gl_pat_black);
  }
  gl_fill(1, 1, FIELD_W - 2, 3, gl_gray(6));                  /* goal shading behind each paddle */
  gl_fill(1, FIELD_H - 4, FIELD_W - 2, 3, gl_gray(6));
  gl_draw_to_bg(false);
}

static void draw_scene(void)
{
  gl_restore_bg();
  char text[4];
  snprintf(text, sizeof(text), "%d", s_ai);
  gl_text(10, 88, text, 4, GL_SET);
  snprintf(text, sizeof(text), "%d", s_player);
  gl_text(10, 140, text, 4, GL_SET);

  gl_fill((int)s_ax, AI_Y, PADDLE_W, PADDLE_H, gl_gray(10));
  gl_rect((int)s_ax, AI_Y, PADDLE_W, PADDLE_H, GL_SET);
  gl_fill((int)s_px, PLAYER_Y, PADDLE_W, PADDLE_H, gl_pat_black);
  gl_hline((int)s_px + 2, PLAYER_Y + 1, PADDLE_W - 4, GL_CLR);

  if (s_state == PS_PLAY) {
    for (int i = 0; i < TRAIL_N; ++i) {
      int r = (BALL_R * (TRAIL_N - i)) / (TRAIL_N + 1);
      if (r >= 1) {
        gl_disc((int)s_tx[i], (int)s_ty[i], r, gl_gray(8 - (i * 2)));
      }
    }
  }
  gl_disc((int)s_bx, (int)s_by, BALL_R, gl_pat_black);
}

static float speed_now(void)
{
  float s = 125.0f + (float)(s_player + s_ai) * 10.0f + (float)s_rally * 7.0f;
  return (s > 250.0f) ? 250.0f : s;
}

static void serve_ball(bool toward_player)
{
  float sp = 125.0f;
  s_vx = (gl_rand_n(2) == 0) ? (sp * 0.35f) : -(sp * 0.35f);
  s_vy = toward_player ? sqrtf((sp * sp) - (s_vx * s_vx)) : -sqrtf((sp * sp) - (s_vx * s_vx));
  s_rally = 0;
  for (int i = 0; i < TRAIL_N; ++i) {
    s_tx[i] = s_bx;
    s_ty[i] = s_by;
  }
}

static void ball_on_paddle(void)
{
  if (s_player_serves) {
    s_bx = s_px + (PADDLE_W / 2);
    s_by = (float)(PLAYER_Y - BALL_R - 1);
  } else {
    s_bx = s_ax + (PADDLE_W / 2);
    s_by = (float)(AI_Y + PADDLE_H + BALL_R + 1);
  }
}

static void pong_start(void)
{
  s_player = 0;
  s_ai = 0;
  s_px = (float)((FIELD_W - PADDLE_W) / 2);
  s_ax = s_px;
  s_player_serves = true;
  s_hold = 0;
  s_ai_speed = 80.0f;
  s_ai_target = s_ax;
  s_state = PS_TITLE;
  draw_background();
  ball_on_paddle();
  draw_scene();
  gl_banner(40, "PONG", "FIRST TO 7", "CLICK TO SERVE");
}

static void move_player(const gl_input_t *in)
{
  int dir = (in->right ? 1 : 0) - (in->left ? 1 : 0);
  if (dir != 0) {
    if (s_hold < 40) {
      ++s_hold;
    }
    bool slow = (dir > 0) ? in->slow_right : in->slow_left;     /* slight switch only: fine positioning */
    float sp = slow ? 32.0f : (120.0f + ((float)s_hold * 4.5f));
    s_px += (float)dir * sp * GL_DT;
  } else {
    s_hold = 0;
  }
  if (s_px < 1.0f) { s_px = 1.0f; }
  if (s_px > (float)(FIELD_W - PADDLE_W - 1)) { s_px = (float)(FIELD_W - PADDLE_W - 1); }
}

static void move_ai(void)
{
  float center = s_ax + (PADDLE_W * 0.5f);
  float diff = s_ai_target - center;
  float step = s_ai_speed * GL_DT;
  if (diff > step) {
    diff = step;
  } else if (diff < -step) {
    diff = -step;
  }
  if ((diff > 0.3f) || (diff < -0.3f)) {
    s_ax += diff;
  }
  if (s_ax < 1.0f) { s_ax = 1.0f; }
  if (s_ax > (float)(FIELD_W - PADDLE_W - 1)) { s_ax = (float)(FIELD_W - PADDLE_W - 1); }
}

static void paddle_bounce(float paddle_left, bool going_up)
{
  float offset = ((s_bx - (paddle_left + (PADDLE_W * 0.5f))) / ((PADDLE_W * 0.5f) + BALL_R));
  if (offset > 1.0f) { offset = 1.0f; }
  if (offset < -1.0f) { offset = -1.0f; }
  ++s_rally;
  float sp = speed_now();
  s_vx = offset * sp * 0.8f;
  float vy2 = (sp * sp) - (s_vx * s_vx);
  float vy = sqrtf((vy2 > 100.0f) ? vy2 : 100.0f);
  s_vy = going_up ? -vy : vy;
  /* the computer aims off-centre a little, so it can be beaten */
  s_ai_target = s_bx + (float)gl_rand_range(-9, 9);
}

static void score_point(bool player_scored)
{
  if (player_scored) {
    ++s_player;
    s_ai_speed += 7.0f;
  } else {
    ++s_ai;
  }
  s_player_serves = !player_scored;
  s_timer = 0;
  if ((s_player >= WIN_SCORE) || (s_ai >= WIN_SCORE)) {
    s_state = PS_OVER;
    draw_scene();
    gl_banner(90, (s_player > s_ai) ? "YOU WIN" : "YOU LOSE", NULL, "CLICK = AGAIN");
  } else {
    s_state = PS_POINT;
  }
}

static void play_step(void)
{
  for (int i = TRAIL_N - 1; i > 0; --i) {
    s_tx[i] = s_tx[i - 1];
    s_ty[i] = s_ty[i - 1];
  }
  s_tx[0] = s_bx;
  s_ty[0] = s_by;

  /* substeps so the ball can't tunnel through a paddle */
  int steps = 1 + (int)(((s_vy < 0.0f) ? -s_vy : s_vy) * GL_DT / 3.0f);
  for (int i = 0; i < steps; ++i) {
    s_bx += s_vx * GL_DT / (float)steps;
    s_by += s_vy * GL_DT / (float)steps;
    if (s_bx < (float)(BALL_R + 1)) {
      s_bx = (float)(BALL_R + 1);
      s_vx = -s_vx;
    } else if (s_bx > (float)(FIELD_W - BALL_R - 2)) {
      s_bx = (float)(FIELD_W - BALL_R - 2);
      s_vx = -s_vx;
    }
    if ((s_vy > 0.0f) && ((s_by + BALL_R) >= PLAYER_Y) && ((s_by - BALL_R) <= (PLAYER_Y + PADDLE_H)) &&
        ((s_bx + BALL_R) >= s_px) && ((s_bx - BALL_R) <= (s_px + PADDLE_W))) {
      s_by = (float)(PLAYER_Y - BALL_R - 1);
      paddle_bounce(s_px, true);
    } else if ((s_vy < 0.0f) && ((s_by - BALL_R) <= (AI_Y + PADDLE_H)) && ((s_by + BALL_R) >= AI_Y) &&
               ((s_bx + BALL_R) >= s_ax) && ((s_bx - BALL_R) <= (s_ax + PADDLE_W))) {
      s_by = (float)(AI_Y + PADDLE_H + BALL_R + 1);
      paddle_bounce(s_ax, false);
    }
    if (s_by > (float)(FIELD_H + 4)) {
      score_point(false);
      return;
    }
    if (s_by < -4.0f) {
      score_point(true);
      return;
    }
  }
}

static void pong_frame(const gl_input_t *in)
{
  switch (s_state) {
    case PS_TITLE:
      if (GL_PRESS(in)) {
        s_state = PS_SERVE;
        s_timer = 0;
      } else {
        gl_idle();
      }
      return;
    case PS_OVER:
      if (GL_CLICK(in)) {
        pong_start();
        s_state = PS_SERVE;
        s_timer = 0;
      } else {
        gl_idle();
      }
      return;
    default:
      break;
  }

  gl_exit_block();
  move_player(in);
  if (s_state == PS_PLAY) {
    /* when the ball is heading away the computer drifts back to the middle */
    if (s_vy > 0.0f) {
      s_ai_target = (float)(FIELD_W / 2);
    }
    move_ai();
    play_step();
  } else if (s_state == PS_SERVE) {
    move_ai();
    ball_on_paddle();
    ++s_timer;
    bool go = s_player_serves ? GL_CLICK(in) : (s_timer > GL_FRAMES(800));
    if (go) {
      serve_ball(!s_player_serves);
      s_state = PS_PLAY;
    }
  } else {                                   /* PS_POINT */
    move_ai();
    if (++s_timer > GL_FRAMES(900)) {
      s_state = PS_SERVE;
      s_timer = 0;
      ball_on_paddle();
    }
  }
  draw_scene();
}

const gl_game_t game_pong = { "PONG", GL_PORTRAIT, pong_start, pong_frame };

#endif /* GAME_ENABLE_PONG */
