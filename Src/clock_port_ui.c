#include "clock_port.h"

#define MENU_VISIBLE     7
#define MENU_ROW_PITCH   16U   /* 7 rows x 16 px = 112 of the 122 px canvas */

/* Shared with clock_port_display.c so st7305_refresh_seconds_partial() sends
   only the units-digit window on the 50/60 ticks where tens don't change. */
extern uint16_t g_sec_partial_x;
extern uint16_t g_sec_partial_w;
static uint8_t s_displayed_sec_tens = 0xFFU;

/* Menu order. The first four entries double as chart indices (g_chart_index
   is set straight from g_menu_selection, and draw_chart_screen() titles the
   chart with menu_items[g_chart_index]), so keep the chart entries first
   and in this order (menu_items[] below must match this enum). */
typedef enum {
  MENU_TEMPERATURE = 0,
  MENU_REL_HUMIDITY,
  MENU_ABS_HUMIDITY,
  MENU_VDDA,
  MENU_LOW_POWER,
  MENU_SECONDS,
  MENU_GAME,
  MENU_SET_TIME,
  MENU_RESET_DATA,
  MENU_RESET_SYSTEM,
  MENU_ITEM_COUNT
} menu_item_t;

#define NUM_MENU_ITEMS   ((int)MENU_ITEM_COUNT)
#define NUM_CHART_MENU_ITEMS  ((int)MENU_LOW_POWER)
#define CHART_VDDA       ((uint8_t)MENU_VDDA)
/* The chart plot is 176 px wide (x 66..242), so with more samples than that
   each cursor step moves one pixel column's worth of samples instead of one. */
#define CHART_PLOT_PIXELS 176U

/* ---- Clock-face layout (logical 250x122 canvas) -------------------------- */
/* Three horizontal bands:
     y   0..17   top readout row   (text baseline FACE_TOP_BASELINE = 14)
     y  19..106  clock digits
     y 108..121  bottom readout row (text baseline FACE_BOT_BASELINE = 119)
   Icon slots the background art (monochromebg_rle.h) should provide - all
   12 px wide, vertically on rows 3..14 of the top band:
     thermometer  x   2..13   -> temperature text starts at x=16
     droplet      x  84..95   -> "RH% abs-g" text starts at x=98
   Bottom band: battery icon at x 2..28, battery voltage at x=30, and uptime
   right-aligned to x=247. */
#define TOP_TEMP_X            16U
#define TOP_HUM_X             98U
#define BOT_VOLT_X            30U
#define BOT_UPTIME_RIGHT_X    247U

/* Seconds face AM/PM tag: x=232, AM level with the digit tops, PM level with
   the digit baseline (only the active one is drawn). */
#define SEC_AMPM_X            232U

/* Battery icon: outline x 2..26 / y 109..119 with a nub and five segments. */
#define BATT_FRAME_X          2U
#define BATT_FRAME_Y          109U
#define BATT_FRAME_W          25U
#define BATT_FRAME_H          11U
#define BATT_SEG_X0           5U
#define BATT_SEG_PITCH        4U
#define BATT_SEG_W            3U
#define BATT_SEG_COUNT        5U
#define BATT_SEG_Y            111U
#define BATT_SEG_H            7U

/* Low-power face: H:MM (left) + AM/PM + temperature (right), all in
   FONT_BIG_LP (38 px). Photoshop-style tracking scaled from the 62 px
   original (-3 px) to this size. */
#define LP_BIG_TRACKING_PX    (-2)
#define LP_BIG_BASELINE_Y     82U
#define LP_TIME_X             6U
#define LP_UNIT_X             234U   /* degree mark x; temp digits end LP_UNIT_GAP_X before it */
#define LP_UNIT_GAP_X         4U
#define LP_AMPM_GAP_X         5U     /* gap between the time and its AM/PM tag */

/* Hard thumbwheel switches auto-repeat while held: fire once immediately,
   wait UI_REPEAT_INITIAL_MS, then keep firing every UI_REPEAT_INTERVAL_MS.
   Slight switches (handled separately below) never repeat - one press is
   one step, no matter how long it's held. */
#define UI_REPEAT_INITIAL_MS   400U
#define UI_REPEAT_INTERVAL_MS  120U

/* profont17_tr doesn't include a degree-sign glyph (confirmed by scanning
   its glyph table), so drawing "\xB0" through fb_draw_string_u8g2() just
   silently skips it (0 advance) - the digit and "C" end up jammed
   together with no gap. Draw a small manual ring instead. */
static void fb_draw_degree_mark(uint16_t x, uint16_t y)
{
  fb_set_pixel((uint16_t)(x + 1U), y, 1U);
  fb_set_pixel((uint16_t)(x + 2U), y, 1U);
  fb_set_pixel(x, (uint16_t)(y + 1U), 1U);
  fb_set_pixel((uint16_t)(x + 3U), (uint16_t)(y + 1U), 1U);
  fb_set_pixel((uint16_t)(x + 1U), (uint16_t)(y + 2U), 1U);
  fb_set_pixel((uint16_t)(x + 2U), (uint16_t)(y + 2U), 1U);
}

/* x for text of width `w` whose right edge should land on `right`; clamps at 0
   instead of wrapping (fb_set_pixel() would then clip the whole string). */
static uint16_t right_aligned_x(uint16_t right, uint16_t w)
{
  return (right > w) ? (uint16_t)(right - w) : 0U;
}

static const char *menu_items[NUM_MENU_ITEMS] = {
  "Temperature", "Rel Humidity", "Abs Humidity", "VDDA",
  "Low Power", "Seconds", "Breakout", "Set Time", "Reset Data", "Reset System"
};

/* Outline-only circle (u8g2.drawCircle() equivalent), used for the chart
   cursor marker. fb_set_pixel() clips out-of-bounds coordinates itself
   (an int16_t cast to uint16_t wraps to a huge value and fails the bounds
   check), so no manual clamping is needed here - same pattern fb_draw_line()
   already relies on. */
static void fb_draw_circle(int16_t cx, int16_t cy, int16_t r)
{
  int16_t x = r;
  int16_t y = 0;
  int16_t err = 0;

  while (x >= y) {
    fb_set_pixel((uint16_t)(cx + x), (uint16_t)(cy + y), 1U);
    fb_set_pixel((uint16_t)(cx + y), (uint16_t)(cy + x), 1U);
    fb_set_pixel((uint16_t)(cx - y), (uint16_t)(cy + x), 1U);
    fb_set_pixel((uint16_t)(cx - x), (uint16_t)(cy + y), 1U);
    fb_set_pixel((uint16_t)(cx - x), (uint16_t)(cy - y), 1U);
    fb_set_pixel((uint16_t)(cx - y), (uint16_t)(cy - x), 1U);
    fb_set_pixel((uint16_t)(cx + y), (uint16_t)(cy - x), 1U);
    fb_set_pixel((uint16_t)(cx + x), (uint16_t)(cy - y), 1U);

    ++y;
    if (err <= 0) {
      err += (2 * y) + 1;
    }
    if (err > 0) {
      --x;
      err -= (2 * x) + 1;
    }
  }
}

/* Powers of 10 for 0-5 decimal places - covers the base 1/2/3 decimal
   precisions plus the +1 (axis labels) / +2 (cursor) bumps added below. */
static int32_t decimal_scale(uint8_t decimals)
{
  static const int32_t scales[6] = {1L, 10L, 100L, 1000L, 10000L, 100000L};
  return (decimals <= 5U) ? scales[decimals] : scales[5];
}

static void format_fixed_float(float value, uint8_t decimals, char *buffer, size_t buffer_size)
{
  int32_t scale = decimal_scale(decimals);

  float scaled_value = value * (float)scale;
  int32_t rounded_value = (scaled_value < 0.0f)
                            ? (int32_t)(scaled_value - 0.5f)
                            : (int32_t)(scaled_value + 0.5f);
  bool negative = rounded_value < 0;
  int32_t magnitude = negative ? -rounded_value : rounded_value;
  int32_t whole = magnitude / scale;
  int32_t fraction = magnitude % scale;

  if (decimals == 0U) {
    snprintf(buffer, buffer_size, "%s%ld", negative ? "-" : "", (long)whole);
  } else {
    snprintf(buffer, buffer_size, "%s%ld.%0*ld", negative ? "-" : "", (long)whole, (int)decimals, (long)fraction);
  }
}

/* VDDA uses three decimals; the other charts use one. */
static uint8_t base_chart_decimals(uint8_t chart_index)
{
  if (chart_index == CHART_VDDA) {
    return 3U;
  }
  return 1U;
}

/* Y-axis labels (min/mid/max), shown on every chart: one extra decimal of
   precision over the base. */
static void format_chart_value(uint8_t chart_index, float value, char *buffer, size_t buffer_size)
{
  format_fixed_float(value, (uint8_t)(base_chart_decimals(chart_index) + 1U), buffer, buffer_size);
}

/* Cursor readout on the currently-viewed chart: two extra decimals of
   precision over the base (one more than the axis labels). */
static void format_chart_value_cursor(uint8_t chart_index, float value, char *buffer, size_t buffer_size)
{
  format_fixed_float(value, (uint8_t)(base_chart_decimals(chart_index) + 2U), buffer, buffer_size);
}

float get_history_value(uint8_t chart_index, uint16_t raw_index)
{
  uint16_t c_count = g_hist_count;
  uint16_t c_head = g_hist_head;
  uint16_t capacity = MAX_SAMPLES;
  uint16_t index = (c_count < capacity) ? raw_index : (uint16_t)((c_head + raw_index) % capacity);
  switch (chart_index) {
    case 0U:
      return g_hist_temp[index];
    case 1U:
      return g_hist_rh[index];
    case 2U:
      return g_hist_abs_hum[index];
    case CHART_VDDA:
      return g_hist_vdda[index];
    default:
      return 0.0f;
  }
}

void record_history_sample(void)
{
  g_hist_temp[g_hist_head] = g_temperature_c;
  g_hist_rh[g_hist_head] = g_humidity_pct;
  g_hist_abs_hum[g_hist_head] = g_abs_humidity;

  g_hist_vdda[g_hist_head] = g_vdda_voltage;

  g_hist_head = (g_hist_head + 1U) % MAX_SAMPLES;
  if (g_hist_count < MAX_SAMPLES) {
    ++g_hist_count;
  }

}

/* ---------------------------------------------------------------------- */
/* Shared clock-face helpers                                               */
/* ---------------------------------------------------------------------- */

/* Static parts of the clock face. With USE_RLE_BACKGROUND=1 this is the
   converted 250x122 art; otherwise a built-in stand-in: two separator lines
   and the battery icon (no thermometer/droplet/pressure icons). */
static void draw_background(void)
{
#if USE_RLE_BACKGROUND
  fb_draw_rle_bitmap(0U, 0U, BG_ART_WIDTH, BG_ART_HEIGHT, epd_bitmap_rle);
#else
  fb_draw_line(2, 18, 247, 18, 1U);
  fb_draw_line(2, 107, 247, 107, 1U);
  fb_draw_frame(BATT_FRAME_X, BATT_FRAME_Y, BATT_FRAME_W, BATT_FRAME_H, 1U);
  fb_draw_rect((uint16_t)(BATT_FRAME_X + BATT_FRAME_W), (uint16_t)(BATT_FRAME_Y + 3U), 2U, 5U, 1U);
  for (uint16_t i = 0U; i < BATT_SEG_COUNT; ++i) {
    fb_draw_rect((uint16_t)(BATT_SEG_X0 + (i * BATT_SEG_PITCH)), BATT_SEG_Y, BATT_SEG_W, BATT_SEG_H, 1U);
  }
#endif
}

/* Top-left readout: "<value>°C" in the small font at the spot the
   prerendered art leaves for it. Used for temperature on the seconds face
   and for humidex on the low-power face. */
static void draw_top_left_celsius(float value_c)
{
  char buffer[16];
  format_fixed_float(value_c, 1U, buffer, sizeof(buffer));
  uint16_t num_width = fb_draw_string_u8g2(FONT_SMALL, TOP_TEMP_X, FACE_TOP_BASELINE, buffer, 1U);
  /* Degree ring level with the cap height, then the "C" right after it. */
  fb_draw_degree_mark((uint16_t)(TOP_TEMP_X + num_width + 2U), (uint16_t)(FACE_TOP_BASELINE - 9U));
  fb_draw_string_u8g2(FONT_SMALL, (uint16_t)(TOP_TEMP_X + num_width + 8U), FACE_TOP_BASELINE, "C", 1U);
}

/* Humidex (Environment Canada formula):
 *   humidex = T + 0.5555 * (e - 10)
 * where e is the vapour pressure in hPa derived from the dew point:
 *   e = 6.11 * exp(5417.7530 * (1/273.16 - 1/(Td + 273.16)))
 * Dew point comes from the Magnus formula using the SHT40 temperature and
 * relative humidity. RH is clamped to 1..100% so a failed/zero humidity read
 * can't send logf() to -infinity. */
static float calculate_humidex(float temp_c, float rh_pct)
{
  if (rh_pct < 1.0f) {
    rh_pct = 1.0f;
  } else if (rh_pct > 100.0f) {
    rh_pct = 100.0f;
  }

  float gamma = logf(rh_pct / 100.0f) + ((17.62f * temp_c) / (243.12f + temp_c));
  float dew_point_c = (243.12f * gamma) / (17.62f - gamma);
  float dew_point_k = dew_point_c + 273.16f;
  float vapour_pressure_hpa = 6.11f * expf(5417.7530f * ((1.0f / 273.16f) - (1.0f / dew_point_k)));

  return temp_c + (0.5555f * (vapour_pressure_hpa - 10.0f));
}

/* Big-font text with custom tracking. fb_draw_string_u8g2() returns the
   advance of what it drew, so each glyph is drawn on its own and the cursor
   moves by that advance plus LP_BIG_TRACKING_PX. The width helper uses the
   font's normal whole-string width and removes one tracking step per gap, so
   centring/right-justifying lines up with what draw_big_text_tracked()
   actually produces. */
static uint16_t big_text_width_tracked(const char *text)
{
  size_t length = strlen(text);
  if (length == 0U) {
    return 0U;
  }
  int32_t width = (int32_t)fb_string_width_u8g2(FONT_BIG_LP, text)
                  + ((int32_t)(length - 1U) * (int32_t)LP_BIG_TRACKING_PX);
  return (width > 0) ? (uint16_t)width : 0U;
}

static void draw_big_text_tracked(uint16_t x, uint16_t baseline_y, const char *text)
{
  int32_t cursor_x = (int32_t)x;
  char glyph[2] = { 0, 0 };

  for (size_t i = 0U; text[i] != '\0'; ++i) {
    glyph[0] = text[i];
    uint16_t advance = fb_draw_string_u8g2(FONT_BIG_LP, (uint16_t)cursor_x, baseline_y, glyph, 1U);
    cursor_x += (int32_t)advance + (int32_t)LP_BIG_TRACKING_PX;
  }
}
/* Formats a duration in seconds as "12d 3h 45m", or "2y 40d 5h" past a year.
   Same format the uptime readout always uses. */
static void format_duration_dhm(uint32_t total_secs, char *buffer, size_t buffer_size)
{
  uint32_t days = total_secs / 86400U;
  uint32_t hours = (total_secs % 86400U) / 3600U;
  uint32_t mins = (total_secs % 3600U) / 60U;

  if (days > 365U) {
    uint32_t years = days / 365U;
    uint32_t rem_days = days % 365U;
    snprintf(buffer, buffer_size, "%luy %lud %luh",
             (unsigned long)years, (unsigned long)rem_days, (unsigned long)hours);
  } else {
    snprintf(buffer, buffer_size, "%lud %luh %lum",
             (unsigned long)days, (unsigned long)hours, (unsigned long)mins);
  }
}

static void draw_readouts(void)
{
  char buffer[32];
  char humidity_buffer[16];
  char abs_humidity_buffer[16];

  format_fixed_float(g_humidity_pct, 0U, humidity_buffer, sizeof(humidity_buffer));
  format_fixed_float(g_abs_humidity, 1U, abs_humidity_buffer, sizeof(abs_humidity_buffer));
  snprintf(buffer, sizeof(buffer), "%s%% %sg", humidity_buffer, abs_humidity_buffer);
  fb_draw_string_u8g2(FONT_SMALL, TOP_HUM_X, FACE_TOP_BASELINE, buffer, 1U);

  format_fixed_float(g_vdda_voltage, 3U, buffer, sizeof(buffer));
  size_t voltage_length = strlen(buffer);
  if (voltage_length + 2U < sizeof(buffer)) {
    buffer[voltage_length] = 'v';
    buffer[voltage_length + 1U] = '\0';
  }
  fb_draw_string_u8g2(FONT_SMALL, BOT_VOLT_X, FACE_BOT_BASELINE, buffer, 1U);

  /* Uptime, bottom-right, prefixed with "UP:". */
  char uptime_duration[24];
  format_duration_dhm(g_epoch_seconds - g_boot_epoch, uptime_duration, sizeof(uptime_duration));
  snprintf(buffer, sizeof(buffer), "UP: %s", uptime_duration);
  uint16_t uptime_width = fb_string_width_u8g2(FONT_SMALL, buffer);
  fb_draw_string_u8g2(FONT_SMALL, right_aligned_x(BOT_UPTIME_RIGHT_X, uptime_width), FACE_BOT_BASELINE, buffer, 1U);

}

/*
 * Seconds face: big ticking clock. Full redraw once a minute, then only the
 * seconds digits are redrawn and sent.
 */
void draw_clock_face_full(void)
{
  fb_clear();
  draw_background();
  uint32_t hours24 = (g_epoch_seconds % 86400U) / 3600U;
  uint32_t minutes = (g_epoch_seconds % 3600U) / 60U;
  uint32_t seconds = g_epoch_seconds % 60U;

  uint8_t h12 = (uint8_t)(hours24 % 12U);
  if (h12 == 0U) {
    h12 = 12U;
  }
  bool pm = hours24 >= 12U;

  /* AM/PM tag: AM level with the digit tops, PM level with the baseline. */
  fb_draw_string_u8g2(FONT_SMALL, SEC_AMPM_X,
                      pm ? FACE_BIG_BASELINE : (uint16_t)(FACE_BIG_BASELINE - FACE_BIG_ASCENT + 10U),
                      pm ? "PM" : "AM", 1U);

  /* "H:MM:" right-justified against the fixed seconds position; the hour grows
     leftwards ("1:05:" vs "12:05:"). */
  char time_buf[12];
  char secs_buf[4];
  snprintf(time_buf, sizeof(time_buf), "%u:%02u:", (unsigned)h12, (unsigned)minutes);
  snprintf(secs_buf, sizeof(secs_buf), "%02u", (unsigned)seconds);

  uint16_t time_width = fb_string_width_u8g2(FONT_BIG, time_buf);
  fb_draw_string_u8g2(FONT_BIG, right_aligned_x(FACE_SEC_X, time_width), FACE_BIG_BASELINE, time_buf, 1U);
  fb_draw_string_u8g2(FONT_BIG, FACE_SEC_X, FACE_BIG_BASELINE, secs_buf, 1U);

  s_displayed_sec_tens = (uint8_t)(seconds / 10U);
  g_sec_partial_x = SEC_RECT_X;
  g_sec_partial_w = SEC_RECT_W;

  draw_top_left_celsius(g_temperature_c);
  draw_readouts();
}

void draw_clock_face_seconds(void)
{
  uint32_t seconds = g_epoch_seconds % 60U;
  uint8_t tens = (uint8_t)(seconds / 10U);
  uint8_t units = (uint8_t)(seconds % 10U);

  if (tens == s_displayed_sec_tens) {
    /* Tens digit is unchanged (50 out of 60 seconds): repaint and DMA only
       the units digit sub-rectangle. */
    char tens_buf[2] = { (char)('0' + tens), '\0' };
    char units_buf[2] = { (char)('0' + units), '\0' };
    uint16_t tens_w = fb_string_width_u8g2(FONT_BIG, tens_buf);
    uint16_t units_x = (uint16_t)(FACE_SEC_X + tens_w);
    uint16_t units_w = (uint16_t)((SEC_RECT_X + SEC_RECT_W) - units_x);

    fb_draw_rect(units_x, SEC_RECT_Y, units_w, SEC_RECT_H, 0U);
    fb_draw_string_u8g2(FONT_BIG, units_x, FACE_BIG_BASELINE, units_buf, 1U);

    g_sec_partial_x = units_x;
    g_sec_partial_w = units_w;
  } else {
    /* Tens digit rolled over (10 out of 60 seconds): repaint and DMA the
       full two-digit seconds window. */
    char secs_buf[4];
    snprintf(secs_buf, sizeof(secs_buf), "%02u", (unsigned)seconds);

    fb_draw_rect(SEC_RECT_X, SEC_RECT_Y, SEC_RECT_W, SEC_RECT_H, 0U);
    fb_draw_string_u8g2(FONT_BIG, FACE_SEC_X, FACE_BIG_BASELINE, secs_buf, 1U);

    s_displayed_sec_tens = tens;
    g_sec_partial_x = SEC_RECT_X;
    g_sec_partial_w = SEC_RECT_W;
  }
}

/*
 * Low-power clock face. Nothing ticks; redrawn once a minute (main.c):
 *   - H:MM in FONT_BIG_LP at the left with a small AM (top) / PM (bottom) tag,
 *   - temperature in the same font right-justified, with a small "°C" up and
 *     to the right of it,
 *   - humidex in the top-left slot where the seconds face shows temperature,
 *   - the usual readouts.
 * (The 384x168 layout had the temperature left and the time right; at 250 px
 * wide that order doesn't fit with AM/PM, so the time takes the left side.)
 */
void draw_clock_face_low_power(void)
{
  char buffer[32];

  fb_clear();
  draw_background();
  uint32_t hours24 = (g_epoch_seconds % 86400U) / 3600U;
  uint32_t minutes = (g_epoch_seconds % 3600U) / 60U;
  uint8_t h12 = (uint8_t)(hours24 % 12U);
  if (h12 == 0U) {
    h12 = 12U;
  }
  bool pm = hours24 >= 12U;

  uint16_t digit_top = fb_font_glyph_top(FONT_BIG_LP, '0');
  uint16_t big_top_y = (uint16_t)(LP_BIG_BASELINE_Y - digit_top);

  /* Time, no leading zero on the hour - change "%u:%02u" to "%02u:%02u" for a
     zero-padded hour. */
  snprintf(buffer, sizeof(buffer), "%u:%02u", (unsigned)h12, (unsigned)minutes);
  uint16_t time_width = big_text_width_tracked(buffer);
  draw_big_text_tracked(LP_TIME_X, LP_BIG_BASELINE_Y, buffer);

  /* AM/PM tag right after the time: AM level with the digit tops, PM with the baseline. */
  fb_draw_string_u8g2(FONT_SMALL, (uint16_t)(LP_TIME_X + time_width + LP_AMPM_GAP_X),
                      pm ? LP_BIG_BASELINE_Y : (uint16_t)(big_top_y + 10U), pm ? "PM" : "AM", 1U);

  /* Temperature, right-justified so its degree mark lands on LP_UNIT_X. */
  format_fixed_float(g_temperature_c, 1U, buffer, sizeof(buffer));
  uint16_t temp_width = big_text_width_tracked(buffer);
  uint16_t temp_x = right_aligned_x((uint16_t)(LP_UNIT_X - LP_UNIT_GAP_X), temp_width);
  draw_big_text_tracked(temp_x, LP_BIG_BASELINE_Y, buffer);

  fb_draw_degree_mark(LP_UNIT_X, big_top_y);
  fb_draw_string_u8g2(FONT_SMALL, (uint16_t)(LP_UNIT_X + 6U), (uint16_t)(big_top_y + 12U), "C", 1U);

  /* Top-left: humidex where the seconds face has the temperature. */
  draw_top_left_celsius(calculate_humidex(g_temperature_c, g_humidity_pct));

  draw_readouts();
}

void draw_menu_screen(void)
{
  fb_clear();
  for (uint8_t i = 0U; i < MENU_VISIBLE; ++i) {
    int8_t idx = (int8_t)(g_menu_scroll_offset + i);
    if (idx >= (int8_t)NUM_MENU_ITEMS) {
      break;
    }
    uint16_t y = (uint16_t)(14U + (i * MENU_ROW_PITCH));   /* text baseline */
    fb_draw_string_u8g2(FONT_SMALL, 14U, y, menu_items[idx], 1U);
    if (idx == g_menu_selection) {
      fb_draw_frame(4U, (uint16_t)(y - 12U), 242U, 16U, 1U);
    }
  }
}

static uint32_t build_epoch_from_temp_time(uint32_t current_epoch, uint8_t hour, uint8_t minute)
{
  uint32_t day_start = current_epoch - (current_epoch % 86400U);
  return day_start + ((uint32_t)hour * 3600U) + ((uint32_t)minute * 60U);
}

void draw_set_time_screen(void)
{
  char buffer[16];
  fb_clear();
  const char *title = "Set System Time";
  uint16_t title_width = fb_string_width_u8g2(FONT_SMALL, title);
  fb_draw_string_u8g2(FONT_SMALL, right_aligned_x((uint16_t)((DISPLAY_WIDTH + title_width) / 2U), title_width), 20U, title, 1U);

  /* "HH:MM" in FONT_BIG: 4 digits x 30 px + colon 17 px = 137 px, centred. */
  snprintf(buffer, sizeof(buffer), "%02u:%02u", g_temp_hour, g_temp_minute);
  uint16_t time_width = fb_string_width_u8g2(FONT_BIG, buffer);
  uint16_t x_offset = (uint16_t)((DISPLAY_WIDTH - time_width) / 2U);
  const uint16_t baseline = 82U;
  fb_draw_string_u8g2(FONT_BIG, x_offset, baseline, buffer, 1U);

  /* Underline the field being edited: hours = first two digits (60 px),
     minutes start after the colon (60 + 17 px). */
  if (!g_editing_minutes) {
    fb_draw_rect((uint16_t)(x_offset + 2U), (uint16_t)(baseline + 8U), 56U, 4U, 1U);
  } else {
    fb_draw_rect((uint16_t)(x_offset + 77U + 2U), (uint16_t)(baseline + 8U), 56U, 4U, 1U);
  }
}

/*
 * Ported layout-for-layout from ST7305clock.cpp's drawChart(), including
 * details the first pass dropped: the filled 2px axis bars with tick marks,
 * right-aligned Y labels at per-chart-type precision, the 0/25/50/75/100%
 * X-axis ticks, and the dotted crosshair + circle + "value @ HH:MM" cursor
 * label. The .cpp bails out before drawing anything (including the title)
 * when there's no history yet, so this does too.
 */
void draw_chart_screen(void)
{
  fb_clear();

  uint16_t c_count = g_hist_count;
  if (c_count == 0U) {
    return;
  }

  float min_value = 99999.0f;
  float max_value = -99999.0f;
  for (uint16_t i = 0U; i < c_count; ++i) {
    float value = get_history_value((uint8_t)g_chart_index, i);
    if (value < min_value) {
      min_value = value;
    }
    if (value > max_value) {
      max_value = value;
    }
  }
  if ((max_value - min_value) < 0.0001f) {
    if (g_chart_index == CHART_VDDA) {
      max_value += 0.005f;
      min_value -= 0.005f;
    } else {
      max_value += 1.0f;
      min_value -= 1.0f;
    }
  }

  /* Chart title reuses the menu item strings directly (menu_items[g_chart_index]),
     same as the .cpp's menuItems[chartIndex] - keeps names like "Rel Humidity"
     consistent between the menu and its chart. */
  {
    char title[24];
    if (g_chart_index == CHART_VDDA) {
      snprintf(title, sizeof(title), "%s (V)", menu_items[g_chart_index]);
    } else {
      snprintf(title, sizeof(title), "%s", menu_items[g_chart_index]);
    }
    fb_draw_string_u8g2(FONT_SMALL, 4U, 12U, title, 1U);
  }

  /* 250x122 layout. x_start=64 leaves room for the widest Y-axis label
     ("1013.250" = 8 x 7 px); the title and the cursor readout share the top
     row (title left, readout right-aligned); X tick labels sit under y_bottom
     with the baseline at y_bottom+12 = 118. */
  const int16_t x_start = 64;
  const int16_t x_end = 244;
  const int16_t y_top = 22;
  const int16_t y_bottom = 106;

  /* Axes as filled 2px-thick bars, matching u8g2.drawBox() in the .cpp. */
  fb_draw_rect((uint16_t)x_start, (uint16_t)y_top, 2U, (uint16_t)(y_bottom - y_top + 2), 1U);
  fb_draw_rect((uint16_t)x_start, (uint16_t)y_bottom, (uint16_t)(x_end - x_start), 2U, 1U);

  char buffer[32];
  int16_t y_mid = (int16_t)(y_top + (y_bottom - y_top) / 2);
  float mid_value = (max_value + min_value) / 2.0f;

  /* Y-axis tick marks. */
  fb_draw_line((int16_t)(x_start - 4), y_top, x_start, y_top, 1U);
  fb_draw_line((int16_t)(x_start - 4), y_mid, x_start, y_mid, 1U);
  fb_draw_line((int16_t)(x_start - 4), y_bottom, x_start, y_bottom, 1U);

  /* Y-axis labels, right-aligned to their ticks, at per-chart-type precision. */
  format_chart_value((uint8_t)g_chart_index, max_value, buffer, sizeof(buffer));
  uint16_t label_width = fb_string_width_u8g2(FONT_SMALL, buffer);
  fb_draw_string_u8g2(FONT_SMALL, right_aligned_x((uint16_t)(x_start - 6), label_width), (uint16_t)(y_top + 4), buffer, 1U);

  format_chart_value((uint8_t)g_chart_index, mid_value, buffer, sizeof(buffer));
  label_width = fb_string_width_u8g2(FONT_SMALL, buffer);
  fb_draw_string_u8g2(FONT_SMALL, right_aligned_x((uint16_t)(x_start - 6), label_width), (uint16_t)(y_mid + 4), buffer, 1U);

  format_chart_value((uint8_t)g_chart_index, min_value, buffer, sizeof(buffer));
  label_width = fb_string_width_u8g2(FONT_SMALL, buffer);
  fb_draw_string_u8g2(FONT_SMALL, right_aligned_x((uint16_t)(x_start - 6), label_width), (uint16_t)y_bottom, buffer, 1U);

  /* X-axis ticks & labels: start (0), end (sample count), and 25/50/75%. */
  fb_draw_line(x_start, y_bottom, x_start, (int16_t)(y_bottom + 4), 1U);
  fb_draw_string_u8g2(FONT_SMALL, (uint16_t)(x_start - 2), (uint16_t)(y_bottom + 12), "0", 1U);

  fb_draw_line(x_end, y_bottom, x_end, (int16_t)(y_bottom + 4), 1U);
  snprintf(buffer, sizeof(buffer), "%u", (unsigned)c_count);
  uint16_t end_width = fb_string_width_u8g2(FONT_SMALL, buffer);
  /* Centre on the tick, but keep the last label inside the 250 px canvas. */
  {
    int16_t end_x = (int16_t)(x_end - (int16_t)(end_width / 2U));
    if ((end_x + (int16_t)end_width) > (int16_t)DISPLAY_WIDTH) {
      end_x = (int16_t)(DISPLAY_WIDTH - end_width);
    }
    fb_draw_string_u8g2(FONT_SMALL, (uint16_t)end_x, (uint16_t)(y_bottom + 12), buffer, 1U);
  }

  for (int16_t i = 1; i <= 3; ++i) {
    int16_t tick_x = (int16_t)(x_start + (i * (x_end - x_start)) / 4);
    uint16_t tick_val = (uint16_t)((i * (int32_t)c_count) / 4);
    fb_draw_line(tick_x, y_bottom, tick_x, (int16_t)(y_bottom + 4), 1U);
    snprintf(buffer, sizeof(buffer), "%u", (unsigned)tick_val);
    uint16_t tick_width = fb_string_width_u8g2(FONT_SMALL, buffer);
    fb_draw_string_u8g2(FONT_SMALL, (uint16_t)(tick_x - tick_width / 2), (uint16_t)(y_bottom + 12), buffer, 1U);
  }

  /* Data polyline. The +2/-4 padding on x and the -2/-4 on y keep the trace
     clear of the axis bars, same as the .cpp. */
  int16_t prev_x = -1;
  int16_t prev_y = -1;
  int16_t cursor_x = -1;
  int16_t cursor_y = -1;
  float cursor_value = 0.0f;

  if (g_chart_cursor >= (int16_t)c_count) {
    g_chart_cursor = (int16_t)(c_count - 1U);
  }
  if ((g_chart_cursor < 0) && (c_count > 0U)) {
    g_chart_cursor = (int16_t)(c_count - 1U);
  }

  for (uint16_t i = 0U; i < c_count; ++i) {
    float value = get_history_value((uint8_t)g_chart_index, i);
    int16_t x = (int16_t)(x_start + 2 + (int32_t)(i * (x_end - x_start - 4)) / (c_count > 1U ? (int32_t)(c_count - 1U) : 1));
    int16_t y = (int16_t)(y_bottom - 2 - (int16_t)(((value - min_value) * (float)(y_bottom - y_top - 4)) / (max_value - min_value)));

    if (prev_x != -1) {
      fb_draw_line(prev_x, prev_y, x, y, 1U);
    }
    prev_x = x;
    prev_y = y;

    if ((int16_t)i == g_chart_cursor) {
      cursor_x = x;
      cursor_y = y;
      cursor_value = value;
    }
  }

  /* Cursor: dotted crosshair + circle marker + "value @ HH:MM" label. */
  if (cursor_x != -1) {
    for (int16_t cy = y_top; cy < y_bottom; cy += 4) {
      fb_set_pixel((uint16_t)cursor_x, (uint16_t)cy, 1U);
    }
    for (int16_t cx = x_start; cx < x_end; cx += 4) {
      fb_set_pixel((uint16_t)cx, (uint16_t)cursor_y, 1U);
    }
    fb_draw_circle(cursor_x, cursor_y, 3);

    int32_t time_ago = (int32_t)(c_count - 1U) - (int32_t)g_chart_cursor;
    uint32_t point_time = g_epoch_seconds - ((uint32_t)time_ago * 60U);
    uint32_t h24 = (point_time % 86400U) / 3600U;
    uint32_t m = (point_time % 3600U) / 60U;

    char value_str[16];
    format_chart_value_cursor((uint8_t)g_chart_index, cursor_value, value_str, sizeof(value_str));
    char label[48];
    snprintf(label, sizeof(label), "%s @ %02lu:%02lu", value_str, (unsigned long)h24, (unsigned long)m);
    uint16_t label_w = fb_string_width_u8g2(FONT_SMALL, label);

    /* Top row, right-aligned: the title owns the left side, and the crosshair
       only spans y_top..y_bottom so it can never overlap this text. */
    fb_draw_string_u8g2(FONT_SMALL, right_aligned_x(247U, label_w), 12U, label, 1U);
  }
}

static void reset_history_data(void)
{
  memset(g_hist_temp, 0, sizeof(g_hist_temp));
  memset(g_hist_rh, 0, sizeof(g_hist_rh));
  memset(g_hist_abs_hum, 0, sizeof(g_hist_abs_hum));
  memset(g_hist_vdda, 0, sizeof(g_hist_vdda));
  g_hist_head = 0U;
  g_hist_count = 0U;
}

/* Switch between the Seconds and Low Power clock faces. */
static void set_display_mode(bool low_power)
{
  g_low_power_mode = low_power;
  g_main_needs_full_redraw = true;
}

/* Back to the clock face (whichever mode g_low_power_mode selects) with a
   full redraw. */
static void return_to_main_screen(void)
{
  g_app_state = STATE_MAIN;
  g_main_needs_full_redraw = true;
  g_display_dirty = true;
}

void handle_ui(void)
{
  /* The thumbwheel is wired backwards, so left/right are swapped here (and
     in main.c's startup read): left = PA3/PB3, right = PA6/PA9. */
  bool hard_left = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_3) == GPIO_PIN_RESET);    /* hard left */
  //bool slight_left = (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_3) == GPIO_PIN_RESET); /* slight left */
  bool hard_right = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_6) == GPIO_PIN_RESET);   /* hard right */
  //bool slight_right = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_9) == GPIO_PIN_RESET); /* slight right */

  /* Hard and slight are combined per direction for now - either switch
     registers as that direction. */
  bool up_pressed = hard_left;// || slight_left;      /* combined left: menu up / left on graph */
  bool down_pressed = hard_right;// || slight_right;  /* combined right: menu down / right on graph */
  bool right_pressed = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_8) == GPIO_PIN_RESET);   /* center pushbutton = confirm */

  /* Hard switches auto-repeat while held in menu, chart, and set-time modes;
     slight switches stay a single step per press. */
  static bool s_hard_left_prev = false;
  static bool s_slight_left_prev = false;
  static bool s_hard_right_prev = false;
  static bool s_slight_right_prev = false;
  static bool s_left_repeat_armed = false;
  static bool s_right_repeat_armed = false;
  static uint32_t s_left_next_repeat_ms = 0U;
  static uint32_t s_right_next_repeat_ms = 0U;
  static app_state_t s_prev_app_state = STATE_MAIN;
  uint32_t now_ms = millis_now();
  bool step_left = false;
  bool step_right = false;

  /* On a screen change, treat whatever is already held as seen: prev = the
     current pin state and the repeat disarmed. A switch still down when the
     new screen appears then neither fires its "fresh press" step nor
     auto-repeats; it has to be released and pressed again. */
  if (g_app_state != s_prev_app_state) {
    s_hard_left_prev = hard_left;
    s_hard_right_prev = hard_right;
    s_left_repeat_armed = false;
    s_right_repeat_armed = false;
    s_prev_app_state = g_app_state;
  }


  if (!hard_left) {
    s_left_repeat_armed = false;
  } else if (!s_hard_left_prev) {
    /* Fresh falling edge: fire immediately and arm initial hold delay. */
    step_left = true;
    s_left_repeat_armed = true;
    s_left_next_repeat_ms = now_ms + UI_REPEAT_INITIAL_MS;
  } else if (s_left_repeat_armed &&
             (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_3) == GPIO_PIN_RESET) &&
             ((int32_t)(now_ms - s_left_next_repeat_ms) >= 0)) {
    step_left = true;
    s_left_next_repeat_ms = now_ms + UI_REPEAT_INTERVAL_MS;
  }


  if (!hard_right) {
    s_right_repeat_armed = false;
  } else if (!s_hard_right_prev) {
    /* Fresh falling edge: fire immediately and arm initial hold delay. */
    step_right = true;
    s_right_repeat_armed = true;
    s_right_next_repeat_ms = now_ms + UI_REPEAT_INITIAL_MS;
  } else if (s_right_repeat_armed &&
             (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_6) == GPIO_PIN_RESET) &&
             ((int32_t)(now_ms - s_right_next_repeat_ms) >= 0)) {
    step_right = true;
    s_right_next_repeat_ms = now_ms + UI_REPEAT_INTERVAL_MS;
  }

  s_hard_left_prev = hard_left;
  //s_slight_left_prev = slight_left;
  s_hard_right_prev = hard_right;
  //s_slight_right_prev = slight_right;

  /* The thumb-wheel has no separate "back" input anymore. The only way to
     leave a non-main screen is the pushbutton, so entry/selection/exit is
     handled entirely by right_pressed (the pushbutton) below. */
  if (g_app_state == STATE_SET_TIME) {
    if (step_left) {
      g_last_input_ms = millis_now();
      if (g_editing_minutes) {
        g_temp_minute = (uint8_t)((g_temp_minute < 59U) ? (g_temp_minute + 1U) : 0U);
      } else {
        g_temp_hour = (uint8_t)((g_temp_hour < 23U) ? (g_temp_hour + 1U) : 0U);
      }
      g_display_dirty = true;
    }
    if (step_right) {
      g_last_input_ms = millis_now();
      if (g_editing_minutes) {
        g_temp_minute = (uint8_t)((g_temp_minute > 0U) ? (g_temp_minute - 1U) : 59U);
      } else {
        g_temp_hour = (uint8_t)((g_temp_hour > 0U) ? (g_temp_hour - 1U) : 23U);
      }
      g_display_dirty = true;
    }
  } else {
    if (step_left) {
      g_last_input_ms = millis_now();
      if (g_app_state == STATE_MENU) {
        if (g_menu_selection > 0) {
          --g_menu_selection;
          if (g_menu_selection < g_menu_scroll_offset) {
            g_menu_scroll_offset = g_menu_selection;
          }
        }
        g_display_dirty = true;
      } else if (g_app_state == STATE_CHART) {
        uint16_t c_count = g_hist_count;
        int16_t stride = (int16_t)((c_count > CHART_PLOT_PIXELS) ? (c_count / CHART_PLOT_PIXELS) : 1U);
        if (g_chart_cursor == -1) {
          g_chart_cursor = (int16_t)(c_count - 1U);
        } else {
          g_chart_cursor = (int16_t)((g_chart_cursor > stride) ? (g_chart_cursor - stride) : 0);
        }
        g_display_dirty = true;
      }
    }
    if (step_right) {
      g_last_input_ms = millis_now();
      if (g_app_state == STATE_MENU) {
        if (g_menu_selection < (int8_t)(NUM_MENU_ITEMS - 1)) {
          ++g_menu_selection;
          if (g_menu_selection > g_menu_scroll_offset + (MENU_VISIBLE - 1)) {
            g_menu_scroll_offset = (int8_t)(g_menu_selection - (MENU_VISIBLE - 1));
          }
        }
        g_display_dirty = true;
      } else if (g_app_state == STATE_CHART) {
        uint16_t c_count = g_hist_count;
        int16_t stride = (int16_t)((c_count > CHART_PLOT_PIXELS) ? (c_count / CHART_PLOT_PIXELS) : 1U);
        int16_t last = (int16_t)(c_count - 1U);
        if (g_chart_cursor == -1) {
          g_chart_cursor = last;
        } else {
          g_chart_cursor = (int16_t)(((last - g_chart_cursor) > stride) ? (g_chart_cursor + stride) : last);
        }
        g_display_dirty = true;
      }
    }
  }
  if (right_pressed && !g_right_pressed_prev) {
    g_last_input_ms = millis_now();
    if (g_app_state == STATE_MAIN) {
      g_app_state = STATE_MENU;
      g_menu_selection = 0;
      g_menu_scroll_offset = 0;
      g_display_dirty = true;
    } else if (g_app_state == STATE_MENU) {
      if (g_menu_selection < NUM_CHART_MENU_ITEMS) {
        g_app_state = STATE_CHART;
        g_chart_cursor = -1;
        g_chart_index = (int8_t)g_menu_selection;
        g_display_dirty = true;
      } else {
        switch ((menu_item_t)g_menu_selection) {
          case MENU_LOW_POWER:
            set_display_mode(true);
            return_to_main_screen();
            break;
          case MENU_SECONDS:
            set_display_mode(false);
            return_to_main_screen();
            break;
          case MENU_GAME:
            /* Blocks until the player holds the button (-> back to this menu)
               or walks away (-> clock face). It re-inits the panel into LPM
               before returning, so the main loop only has to redraw. SysTick
               stops in the game's Stop 2 sleeps, so the inactivity timer is
               restarted from here. */
            if (game_run() == GAME_EXIT_IDLE) {
              return_to_main_screen();
            } else {
              g_app_state = STATE_MENU;
              g_display_dirty = true;
            }
            g_last_input_ms = millis_now();
            break;
          case MENU_SET_TIME:
            g_app_state = STATE_SET_TIME;
            g_editing_minutes = false;
            g_temp_hour = (uint8_t)((g_epoch_seconds % 86400U) / 3600U);
            g_temp_minute = (uint8_t)((g_epoch_seconds % 3600U) / 60U);
            g_display_dirty = true;
            break;
          case MENU_RESET_DATA:
            reset_history_data();
            g_boot_epoch = g_epoch_seconds;
            return_to_main_screen();
            break;
          case MENU_RESET_SYSTEM:
            NVIC_SystemReset();
            break;
          default:
            break;
        }
      }
    } else if (g_app_state == STATE_CHART) {
      g_app_state = STATE_MAIN;
      g_main_needs_full_redraw = true;
      g_display_dirty = true;
    } else if (g_app_state == STATE_SET_TIME) {
      if (!g_editing_minutes) {
        g_editing_minutes = true;
        g_display_dirty = true;
      } else {
        uint32_t new_epoch = build_epoch_from_temp_time(g_epoch_seconds, g_temp_hour, g_temp_minute);

        /* Keep the uptime baseline aligned when the user changes the time. */
        int32_t epoch_delta = (int32_t)(new_epoch - g_epoch_seconds);
        g_boot_epoch = (uint32_t)((int32_t)g_boot_epoch + epoch_delta);

        /* 1. Turn on sensor power and allow the DS3231 to boot */
        HAL_GPIO_WritePin(GPIOB, PWR_SENSORS_PIN, GPIO_PIN_SET);
        delay_ms(40U); 

        /* 2. Initialize the I2C bus, write the time, and clean up */
        if (i2c_init()) {
            (void)ds3231_set_epoch(new_epoch);
            i2c_deinit();
        }

        /* 3. Turn the sensor power back off */
        HAL_GPIO_WritePin(GPIOB, PWR_SENSORS_PIN, GPIO_PIN_RESET);
        rtc_set_epoch(new_epoch);
        g_epoch_seconds = new_epoch;
        g_app_state = STATE_MAIN;
        g_main_needs_full_redraw = true;
        g_display_dirty = true;
      }
    }
  }

  g_up_pressed_prev = up_pressed;
  g_down_pressed_prev = down_pressed;
  g_right_pressed_prev = right_pressed;
}