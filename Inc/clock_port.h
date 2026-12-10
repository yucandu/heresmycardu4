#ifndef __CLOCK_PORT_H
#define __CLOCK_PORT_H

#include "main.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define LCD_CS_PIN        GPIO_PIN_4
#define LCD_DC_PIN        GPIO_PIN_0
#define LCD_RST_PIN       GPIO_PIN_2
#define PWR_SENSORS_PIN   GPIO_PIN_0
/* ---- Panel: 2.13" ST7305, 122 x 250 native (portrait) ------------------- */
/* DISPLAY_WIDTH/HEIGHT is the LOGICAL landscape canvas all the drawing code
   uses (250 wide x 122 tall). The panel RAM is portrait-native 122 x 250;
   fb_set_pixel() maps logical (x,y) -> native (121-y, x), exactly like the
   Arduino ST7305 library's setPixel() for the 122x250 variant. */
#define DISPLAY_WIDTH     250U
#define DISPLAY_HEIGHT    122U

/* g_framebuffer is stored in the panel's own wire format (no conversion pass
   before SPI): one byte = 4 columns x 2 rows, 33 bytes (= 11 caset blocks x
   3 bytes) per pair of rows, 125 row pairs. The first visible column sits at
   RAM column PANEL_X_OFFSET (10). */
#define PANEL_NATIVE_W        122U
#define PANEL_NATIVE_H        250U
#define PANEL_X_OFFSET        10U
#define PANEL_CASET_START     0x19U   /* 0x2A column window start (12-px blocks) */
#define PANEL_CASET_BLOCKS    11U     /* 0x19..0x23 */
#define PANEL_RASET_BLOCKS    125U    /* 0x00..0x7C (2-line blocks) */
#define PANEL_BYTES_PER_ROWPAIR (PANEL_CASET_BLOCKS * 3U)   /* 33 */
#define DISPLAY_BYTES         (PANEL_BYTES_PER_ROWPAIR * PANEL_RASET_BLOCKS)  /* 4125 */

/* ---- History storage ------------------------------------------------------ */
/* Per-minute history holds one day of temperature, humidity, absolute
   humidity, and VDDA samples. */
#define RAM_TOTAL_BYTES       (192U * 1024U)
#define RAM_HISTORY_BUDGET    ((RAM_TOTAL_BYTES / 10U) * 8U)   /* 80% = 157,280 B */
#define MAX_SAMPLES           1440U   /* per-minute history */
#define HISTORY_RAM_BYTES    ((size_t)MAX_SAMPLES * 4U * sizeof(float))
_Static_assert(HISTORY_RAM_BYTES <= RAM_HISTORY_BUDGET, "history rings exceed 80% of RAM");
_Static_assert(MAX_SAMPLES <= 32767U,
               "ring sizes must fit int16_t/uint16_t indices");

typedef enum {
  STATE_MAIN = 0,
  STATE_MENU,
  STATE_SET_TIME,
  STATE_CHART
} app_state_t;
extern volatile bool spi_dma_complete;
extern SPI_HandleTypeDef hspi1;
extern I2C_HandleTypeDef hi2c1;
extern uint8_t g_framebuffer[DISPLAY_BYTES];
extern uint32_t g_boot_ms;
extern uint32_t g_last_sensor_ms;
extern volatile  uint32_t g_epoch_seconds;
extern uint32_t g_last_input_ms;
extern uint32_t g_last_clock_tick_ms;
extern volatile  bool g_wake_flag;
extern float g_temperature_c;
extern float g_humidity_pct;
extern float g_abs_humidity;
extern float g_vdda_voltage;      /* VDDA / CR2032 supply voltage, measured through calibrated VREFINT */
extern float g_hist_vdda[MAX_SAMPLES]; /* V, one-minute VDDA history */
extern bool g_display_dirty;

/* Low-power clock face: temperature + HH:MM, redrawn once a minute, instead
   of the ticking seconds clock. Chosen from the menu ("Low Power"/"Seconds"). */
extern bool g_low_power_mode;
/* Result of the most recent DS3231 read. The clock must never be set from
   a timestamp that didn't actually come back this minute. */
extern bool g_ds3231_valid;
extern uint32_t g_ds3231_epoch;
extern app_state_t g_app_state;
extern int8_t g_menu_selection;
extern int8_t g_menu_scroll_offset;
extern bool g_editing_minutes;
extern uint8_t g_temp_hour;
extern uint8_t g_temp_minute;
extern bool g_left_pressed_prev;
extern bool g_up_pressed_prev;
extern bool g_down_pressed_prev;
extern bool g_right_pressed_prev;
extern bool g_button_wake;
extern float g_hist_temp[MAX_SAMPLES];        /* degC */
extern float g_hist_rh[MAX_SAMPLES];          /* % */
extern float g_hist_abs_hum[MAX_SAMPLES];     /* g/m^3 */
extern uint16_t g_hist_head;
extern uint16_t g_hist_count;
extern int16_t g_chart_cursor;
extern int8_t g_chart_index;

void MX_I2C1_Init(void);

int abs_int(int value);
void rtc_set_epoch(uint32_t epoch_s);
uint32_t rtc_get_epoch(void);
void rtc_arm_wake_in_1s(void);
void rtc_arm_wake_at_epoch(uint32_t target_epoch);
/* Wait for `ms`. >= 4 ms: Stop 2 via sleep_stop2_us(). 2..3 ms: core Sleep
   (WFI, woken by the 1 ms SysTick). <= 1 ms: HAL_Delay(). Never shorter
   than asked. */
void sleep_delay(uint32_t ms);
/* Stop 2 wait of at least `us` microseconds, timed by the RTC sub-second
   alarm (resolution 1/(PREDIV_S+1) s = 3.9 ms at PREDIV_S = 255). Rounds up
   to whole RTC ticks and adds one tick for the unknown phase, so the wait is
   never short: 1..2 conversions of 2.1 ms -> 3.9..7.8 ms. */
void sleep_stop2_us(uint32_t us);
void enter_stop2_sleep(void);
void st7305_init(void);
void st7305_reset(void);
void st7305_write_command(uint8_t cmd);
void st7305_write_data(uint8_t data);
void st7305_write_data_buffer(const uint8_t *data, uint16_t len);
void st7305_enter_sleep(void);
void st7305_exit_sleep(void);
void st7305_refresh(void);
void fb_clear(void);
void fb_set_pixel(uint16_t x, uint16_t y, uint8_t value);
void fb_draw_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t value);
void fb_draw_frame(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t value);
void fb_draw_char(uint16_t x, uint16_t y, char ch, uint8_t value);
void fb_draw_string(uint16_t x, uint16_t y, const char *text, uint8_t value);
void fb_draw_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t value);

/* u8g2 compiled-font renderer (see clock_port_font.c) - pass one of
   g_font_big / g_font_small below as the font pointer. `y` is the text
   baseline, matching u8g2's own drawStr() convention. */
uint16_t fb_draw_string_u8g2(const uint8_t *font, uint16_t x, uint16_t y, const char *text, uint8_t value);
uint16_t fb_string_width_u8g2(const uint8_t *font, const char *text);
void fb_draw_rle_bitmap(uint16_t x, uint16_t y, uint16_t w_pixels, uint16_t h_pixels, const uint8_t *comp_data);

/* Font arrays live in the u8g2_font_*.h headers included by
   clock_port_font.c; sizes are left open here so swapping a font only means
   changing the #include + the #defines below. */
extern const uint8_t u8g2_font_logisoso46_tn[];
extern const uint8_t u8g2_font_logisoso38_tn[];
extern const uint8_t u8g2_font_profont15_tr[];
extern const unsigned char epd_bitmap_rle[];
#define FONT_BIG     u8g2_font_logisoso46_tn   /* seconds face + set-time digits (46 px tall) */
#define FONT_BIG_LP  u8g2_font_logisoso38_tn   /* low-power face (time + temperature) */
#define FONT_SMALL   u8g2_font_profont15_tr    /* readouts, menu, chart, AM/PM (9 px caps, 7 px advance) */

/* Height of a glyph above the baseline (bbox height + y offset), read from the
   font itself - lets the layout code stay correct if a font is swapped. */
uint8_t fb_font_glyph_top(const uint8_t *font, char ch);

/* 1 = draw the converted 250x122 background art (monochromebg_rle.h) behind
   the clock faces. 0 = draw a built-in placeholder (battery outline +
   separator lines) so the firmware runs before the art is converted. */
#define USE_RLE_BACKGROUND   0
#define BG_ART_WIDTH         250U
#define BG_ART_HEIGHT        122U

/* ---- Clock-face geometry shared by the UI and the partial-refresh code --- */
#define FACE_TOP_BASELINE     14U    /* top readout row text baseline */
#define FACE_BOT_BASELINE     119U   /* bottom readout row text baseline */
#define FACE_BIG_ASCENT       46U    /* FONT_BIG digit height */
#define FACE_BIG_BASELINE     86U    /* seconds-face digit baseline */
#define FACE_SEC_X            168U   /* left edge of the two seconds digits */
#define FACE_SEC_DIGITS_W     60U    /* 2 x 30 px advance of FONT_BIG */
/* Rectangle (logical coords) the seconds partial refresh redraws + sends. */
#define SEC_RECT_X            (FACE_SEC_X)
#define SEC_RECT_Y            (FACE_BIG_BASELINE - FACE_BIG_ASCENT - 1U)
#define SEC_RECT_W            (FACE_SEC_DIGITS_W)
#define SEC_RECT_H            (FACE_BIG_ASCENT + 2U)

void st7305_refresh_seconds_partial(void);

extern uint32_t g_boot_epoch;
extern bool g_main_needs_full_redraw;

/* draw_clock_face_full() is the Seconds face (big ticking clock): full redraw
   once a minute, then draw_clock_face_seconds() + the partial SPI window every
   second. */
void draw_clock_face_full(void);
void draw_clock_face_seconds(void);
void draw_clock_face_low_power(void);

uint32_t millis_now(void);
void delay_ms(uint32_t ms);
bool i2c_init(void);
void i2c_deinit(void);
bool i2c_write(uint8_t addr, const uint8_t *data, uint16_t len);
bool i2c_read(uint8_t addr, uint8_t *data, uint16_t len);
bool i2c_writeread(uint8_t addr, const uint8_t *wdata, uint16_t wlen, uint8_t *rdata, uint16_t rlen);
void sleep_pins(void);
void wake_pins(void);

bool ds3231_begin(void);
bool ds3231_now(uint32_t *epoch_s);
bool ds3231_set_epoch(uint32_t epoch_s);
void update_sensors(void);

/* I2C3: SHT40, always powered (clock_port_i2c3.c). Wrap bus use in
   i2c3_begin()/i2c3_end() unless a function says it brackets the bus itself. */
void i2c3_begin(void);
void i2c3_end(void);
bool sht40_read(float *temperature_c, float *humidity_pct);

/* ---- Portrait Breakout (clock_port_game.c) ---------------------------------
   game_run() blocks until the player holds the button (back to the menu) or
   leaves it idle (back to the clock face), and restores the low-power panel
   init before it returns. */
typedef enum {
  GAME_EXIT_MENU = 0,
  GAME_EXIT_IDLE
} game_exit_t;
game_exit_t game_run(void);          /* Breakout */
/* Games menu (clock_port_games.c): lists every enabled game, runs the chosen one. */
game_exit_t games_run(void);

/* Panel: full re-init into High Power Mode at a game frame rate (see
   ST7305_GAME_HZ in clock_port_display.c), and windowed refresh. The window is
   given in the panel's own blocks: CASET block = 12 px of RAM column (3 bytes
   per row pair), RASET block = 2 native rows. The data comes from g_framebuffer. */
void st7305_init_game(void);

/* Panel rate while the game runs: 25 (25.5 Hz) or 32. The game is locked to the
   panel's TE pulses, so this is also the game's frame rate. */
#ifndef ST7305_GAME_HZ
#define ST7305_GAME_HZ 25
#endif

/* TE (panel vsync, wired to PB1 = LCD_TE). st7305_te_enable(true) makes PB1 a
   rising-edge EXTI line that wakes Stop 2 and sets g_te_flag; false puts the pin
   back to analog. The panel only drives TE after st7305_init_game() (0x35). */
void st7305_te_enable(bool enable);
extern volatile bool g_te_flag;
extern volatile uint32_t g_te_edges;       /* debug: TE edges seen */
extern volatile uint32_t g_te_timeouts;    /* debug: waits that gave up on TE */
void st7305_refresh_blocks(uint8_t caset_first, uint8_t caset_last,
                           uint8_t raset_first, uint8_t raset_last);

/* RTC time base for the game: SSR ticks (1/256 s). All tick arguments must be
   below 256.
   rtc_subsec_ticks()      current SSR value, usable as a mark;
   rtc_ticks_elapsed()     ticks since *mark_ticks, and moves the mark to now;
   sleep_stop2_until()     Stop 2 until `ticks` have passed since `start_ticks`
                           (returns the ticks elapsed). With stop_on_button it
                           also returns early once the push button (PA8) is down;
   sleep_stop2_until_te()  Stop 2 until the next TE edge (g_te_flag), or until
                           `timeout_ticks` after `start_ticks` if TE never comes.
                           Returns true if the TE edge arrived. Clears g_te_flag. */
uint32_t rtc_subsec_ticks(void);
uint32_t rtc_ticks_elapsed(uint32_t *mark_ticks);
uint32_t sleep_stop2_until(uint32_t start_ticks, uint32_t ticks, bool stop_on_button);
bool sleep_stop2_until_te(uint32_t start_ticks, uint32_t timeout_ticks);

void draw_menu_screen(void);
void draw_set_time_screen(void);
void draw_chart_screen(void);
void handle_ui(void);
void record_history_sample(void);
float get_history_value(uint8_t chart_index, uint16_t raw_index);

#endif
