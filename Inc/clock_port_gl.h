/*
 * clock_port_gl.h  -  tiny game engine for the 122 x 250 ST7305 (see clock_port_gl.c)
 *
 * Games draw into a 1-bit row-major "shadow" buffer in their own logical
 * orientation. The engine converts it to the panel's wire format and sends it
 * with the same TE-locked / Stop 2 loop that Breakout uses.
 *
 *   GL_PORTRAIT   122 x 250, logical (x,y) = panel-native (x,y). Turn the
 *                 clock 90 deg clockwise (same as Breakout).
 *   GL_LANDSCAPE  250 x 122, the normal clock reading orientation.
 */
#ifndef CLOCK_PORT_GL_H
#define CLOCK_PORT_GL_H

#include "clock_port.h"

#ifndef GAME_FLIP_180
#define GAME_FLIP_180        0      /* portrait games only */
#endif
#ifndef GAME_WHEEL_REVERSE
#define GAME_WHEEL_REVERSE   0
#endif

/* Frame rate = panel rate (see ST7305_GAME_HZ). Write game timing against these. */
#if ST7305_GAME_HZ == 25
#define GL_FPS               25.5f
#else
#define GL_FPS               32.0f
#endif
#define GL_DT                (1.0f / GL_FPS)
#define GL_FRAMES(ms)        ((int)((((float)(ms)) * GL_FPS) / 1000.0f + 0.5f))

typedef enum { GL_PORTRAIT = 0, GL_LANDSCAPE = 1 } gl_orient_t;

/* Pixel ops */
#define GL_CLR   0
#define GL_SET   1
#define GL_XOR   2

/* Thumbwheel: each direction has a hard switch (PA3 / PA6) and a slight switch
   (PB3 / PA9). `left` / `right` are true for either, so every game responds to
   both; `slow_left` / `slow_right` are true when ONLY the slight switch is
   closed - paddle games use that for slow, precise movement.
   Buttons: the centre push button (PA8) cannot be pressed together with a wheel
   direction; BTN_A (PB12) can, so games use it for "rotate + thrust", "move +
   fire" and the like. Holding PA8 for a second leaves the game (unless the game
   calls gl_exit_block()). */
typedef struct {
  bool left, right;                /* levels: hard or slight switch */
  bool slow_left, slow_right;      /* levels: slight switch only */
  bool button;                     /* push button level (PA8) */
  bool btn_a;                      /* BTN_A level (PB12) */
  bool left_press, right_press;    /* rising edges this frame */
  bool press;                      /* push button rising edge */
  bool btn_a_press;                /* BTN_A rising edge */
  bool click;                      /* push button released after a short (<1 s) press */
  uint16_t held;                   /* frames the push button has been down (0 = up) */
  uint16_t released_after;         /* frames it had been down, on the frame it was released */
} gl_input_t;

#define GL_ACT(in)     ((in)->button || (in)->btn_a)         /* either button held        */
#define GL_PRESS(in)   ((in)->press || (in)->btn_a_press)    /* either button just pressed */
#define GL_CLICK(in)   ((in)->click || (in)->btn_a_press)    /* a tap on either button     */

typedef struct {
  const char *name;
  gl_orient_t orient;
  void (*start)(void);                    /* new game: draw the first scene */
  void (*frame)(const gl_input_t *in);    /* once per panel frame */
} gl_game_t;

/* ---- Session / loop ------------------------------------------------------ */
void gl_pins_init(void);            /* PB3 / PA9 / PB12 as pulled-up inputs (safe to call repeatedly) */
void gl_session_begin(void);        /* panel -> High Power Mode + TE            */
void gl_session_end(void);          /* panel -> LPM, blank                       */
game_exit_t gl_run(const gl_game_t *g);   /* GAME_EXIT_MENU (hold) or GAME_EXIT_IDLE */
void gl_quit(void);                 /* call from frame(): end this game after this frame */
void gl_idle(void);                 /* call from frame(): nothing animates; sleep until the button */
void gl_exit_block(void);           /* call every frame in which holding the button must NOT exit */
extern uint32_t gl_frames;          /* frames since gl_run() started */
extern int gl_w, gl_h;              /* logical size of the current orientation */

/* ---- Random / helpers ---------------------------------------------------- */
uint32_t gl_rand(void);
int      gl_rand_n(int n);          /* 0 .. n-1 */
int      gl_rand_range(int lo, int hi);   /* lo .. hi inclusive */

typedef struct { uint8_t n; } gl_rep_t;   /* wheel auto-repeat */
bool gl_rep(gl_rep_t *r, bool level, uint8_t delay_frames, uint8_t period_frames);

/* ---- Drawing ------------------------------------------------------------- */
void gl_clear(void);
void gl_draw_to_bg(bool bg);        /* redirect all drawing to the background layer */
void gl_save_bg(void);              /* background := screen */
void gl_restore_bg(void);           /* screen := background */
void gl_bg_scroll_left(int n);      /* scroll background left by n px (any n >= 0) */

void gl_pset(int x, int y, int op);
bool gl_pget(int x, int y);
bool gl_bg_pget(int x, int y);
void gl_hline(int x, int y, int w, int op);
void gl_vline(int x, int y, int h, int op);
void gl_line(int x0, int y0, int x1, int y1, int op);
void gl_rect(int x, int y, int w, int h, int op);          /* outline */
void gl_circle(int cx, int cy, int r, int op);
void gl_fill(int x, int y, int w, int h, const uint8_t *pat);      /* opaque pattern fill */
void gl_fill_or(int x, int y, int w, int h, const uint8_t *pat);   /* only sets black */
void gl_fill_clr(int x, int y, int w, int h, const uint8_t *pat);  /* clears where pattern is set */
void gl_disc(int cx, int cy, int r, const uint8_t *pat);           /* opaque pattern disc */
/* Vertical pattern run whose pattern columns follow `phase` (e.g. a world x)
   instead of the screen x - keeps dither from crawling on scrolling terrain. */
void gl_vfill_phase(int x, int y, int h, const uint8_t *pat, int phase);

/* Raw access for custom blitters: first byte of row y in the current draw target
   (portrait stride 20 bytes, landscape 32). Bit 7 of a byte = leftmost pixel. */
uint8_t *gl_row_ptr(int y);

/* Patterns: 8 bytes, row y uses pat[y & 7], bit 7 = leftmost pixel of the byte. */
extern const uint8_t gl_pat_black[8];
extern const uint8_t gl_pat_white[8];
extern const uint8_t gl_pat_hatch[8];       /* \ diagonal lines */
extern const uint8_t gl_pat_hatch_r[8];     /* / diagonal lines */
extern const uint8_t gl_pat_hlines[8];
extern const uint8_t gl_pat_vlines[8];
extern const uint8_t gl_pat_check[8];       /* 50 % checkerboard */
extern const uint8_t gl_pat_dots[8];        /* 25 % */
extern const uint8_t gl_pat_brick[8];
const uint8_t *gl_gray(int level);          /* ordered-dither gray: 0 (white) .. 16 (black) */

/* Text: 5x7 font, upper case + digits + punctuation (lower case is shown as upper).
   op GL_SET = black glyphs, GL_CLR = white glyphs (on a black box). Returns width. */
int  gl_text(int x, int y, const char *s, int scale, int op);
int  gl_text_w(const char *s, int scale);
void gl_text_c(int y, const char *s, int scale, int op);       /* centred on the screen */
void gl_text_box(int x, int y, const char *s, int scale);      /* white-filled, framed box with text */

/* Centred message box: optional 2x title, then up to two 1x lines (any may be NULL). */
void gl_banner(int y, const char *title, const char *line1, const char *line2);

/* ASCII-art sprite: rows of 'X' (black), 'o' (white) and '.' (untouched). */
void gl_sprite(int x, int y, const char *const *rows, int h);

#endif
