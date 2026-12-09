#include "screens.h"

#include <Adafruit_GFX.h>

#include "EPD.h"
#include "epd_spi.h"
#include "config.h"

extern uint8_t ImageBW[ALLSCREEN_BYTES];  // Elecrow driver's panel buffer

static const int W = 250, H = 122;  // visible area, landscape
static const uint16_t INK = 1, PAPER = 0;
static GFXcanvas1 canvas(W, H);

// Last picture sent to the panel. Kept in RTC memory so it survives deep sleep;
// the panel needs it to make clean transitions (see showOnPanel).
RTC_DATA_ATTR static uint8_t previous[ALLSCREEN_BYTES];

// Layout (pixels from the top; the screen is 122 tall)
static const int HEADER_H = 20;      // black title bar (title text is 16 px tall)
static const int FOOTER_LINE = 107;  // dotted line above the footer
static const int FOOTER_TEXT_Y = 111;
// While loading, the line moves up to make room for the riding bike underneath.
static const int ANIM_LINE = 96;
static const int BIKE_Y = 98;        // riding bike: 3 rows x 8 px

// ---------- pixel-art drawing helpers ----------
// Everything uses the board's built-in 6x8 pixel font (Adafruit GFX "classic"
// font), scaled up for big text, for a chunky pixel / ASCII-art look.
// Size n = 6n x 8n pixels per character. "\xF8" is the degree sign.
static const char DEG[] = "\xF8";

static void font(int size) {
  canvas.setFont(NULL);
  canvas.setTextSize(size);
  canvas.cp437(true);  // proper code page, so \xF8 is a degree sign
}

static int textWidth(const String &s) {
  int16_t x1, y1;
  uint16_t w, h;
  canvas.getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  return w;
}

// Shorten with ".." until it fits in maxW pixels (current font size).
static String fit(String s, int maxW) {
  if (textWidth(s) <= maxW) return s;
  while (s.length() > 1) {
    s.remove(s.length() - 1);
    s.trim();
    if (textWidth(s + "..") <= maxW) return s + "..";
  }
  return s;
}

// Text with its top-left corner at (x, y).
static void text(const String &s, int x, int y, int size, uint16_t color = INK) {
  font(size);
  canvas.setTextColor(color);
  canvas.setCursor(x, y);
  canvas.print(s);
}
static void textCentered(const String &s, int cx, int y, int size) {
  font(size);
  text(s, cx - textWidth(s) / 2, y, size);
}
static void textRight(const String &s, int right, int y, int size) {
  font(size);
  text(s, right - textWidth(s), y, size);
}

// Dotted lines: every other pixel, like an ASCII "- - - -" rule.
static void dottedH(int y, int x0 = 0, int x1 = W - 1) {
  for (int x = x0; x <= x1; x += 2) canvas.drawPixel(x, y, INK);
}
static void dottedV(int x, int y0, int y1) {
  for (int y = y0; y <= y1; y += 2) canvas.drawPixel(x, y, INK);
}

// Top y for a block `h` pixels tall, centred between the title bar and the footer line.
static int centeredTop(int h) { return HEADER_H + (FOOTER_LINE - HEADER_H - h) / 2; }

// Black title bar.
static void header(const String &title) {
  canvas.fillRect(0, 0, W, HEADER_H, INK);
  font(2);
  String t = fit(title, W - 8);
  text(t, (W - textWidth(t)) / 2, 1, 2, PAPER);  // centered, 3 px of bar below the text
}

// Page indicator: one 7x7 pixel square per screen, filled = current.
static void pageSquares(int index) {
  for (int i = 0; i < NUM_SCREENS; i++) {
    int x = 4 + i * 11;
    if (i == index) canvas.fillRect(x, FOOTER_TEXT_Y, 7, 7, INK);
    else canvas.drawRect(x, FOOTER_TEXT_Y, 7, 7, INK);
  }
}


// The classic ASCII bike, small (6x8 font): 8 chars x 3 rows = 48 x 24 px.
static const char *BIKE[] = {"   __o", " _`\\<,_", "(*)/ (*)"};

static void drawAsciiBike(int x, int y, int size) {
  font(size);
  canvas.setTextColor(INK);
  for (int r = 0; r < 3; r++) {
    canvas.setCursor(x, y + r * 8 * size);
    canvas.print(BIKE[r]);
  }
}

// Footer while fetching: the bike riding along over the sky, with speed lines
// behind it on every other frame. Everything in the sky area is redrawn each
// frame, so the previous bike position is erased.
// Sky behind the riding bike: stars + crescent moon from 5 pm to 5 am, otherwise
// a sun and a small cloud. It is identical in every frame, so only the bike
// moves. skyTop = top of the free area (set by the screen being drawn).
static int skyTop = ANIM_LINE;

int skyOverride = -1;  // debug: -1 = by clock, 0 = force day, 1 = force night

static bool isNight() {
  if (skyOverride >= 0) return skyOverride == 1;
  struct tm t;
  if (!getLocalTime(&t, 0) || t.tm_year < 120) return false;  // clock unknown: day
  return t.tm_hour >= 17 || t.tm_hour < 5;
}

static void drawSky() {
  int top = skyTop, h = H - skyTop;
  if (isNight()) {
    // Crescent moon, upper right: a disc with an offset disc cut out of it.
    int mx = W - 16, my = top + 7;
    canvas.fillCircle(mx, my, 5, INK);
    canvas.fillCircle(mx + 3, my - 2, 5, PAPER);
    // Stars at fixed pseudo-random spots: single pixels and little "+" shapes.
    uint32_t r = 12345;
    for (int i = 0; i < 18; i++) {
      r = r * 1103515245 + 12345;
      int x = 4 + (r >> 8) % (W - 30);
      r = r * 1103515245 + 12345;
      int y = top + 2 + (r >> 8) % max(1, h - 4);
      if (i % 3 == 0) {
        canvas.drawFastHLine(x - 1, y, 3, INK);
        canvas.drawFastVLine(x, y - 1, 3, INK);
      } else {
        canvas.drawPixel(x, y, INK);
      }
    }
  } else {
    // Pixel sun with rays, upper right.
    int sx = W - 16, sy = top + 8;
    canvas.fillCircle(sx, sy, 4, INK);
    for (int a = 0; a < 8; a++) {
      static const int8_t dx[] = {1, 1, 0, -1, -1, -1, 0, 1}, dy[] = {0, 1, 1, 1, 0, -1, -1, -1};
      canvas.drawLine(sx + dx[a] * 6, sy + dy[a] * 6, sx + dx[a] * 8, sy + dy[a] * 8, INK);
    }
    // Small cloud, left of the sun.
    int cx = W - 60, cy = top + 6;
    canvas.drawRoundRect(cx, cy, 22, 7, 3, INK);
    canvas.fillRect(cx + 1, cy + 1, 20, 5, PAPER);
    canvas.drawCircle(cx + 8, cy, 4, INK);
    canvas.fillRect(cx + 4, cy + 1, 9, 5, PAPER);
    canvas.drawFastHLine(cx + 2, cy + 6, 18, INK);
  }
}

static void bikeFooter(int x, int frame) {
  canvas.fillRect(0, skyTop, W, H - skyTop, PAPER);  // no dotted line while loading
  drawSky();
  drawAsciiBike(x, BIKE_Y, 1);
  if (frame % 2 == 1) {  // speed lines
    font(1);
    canvas.setTextColor(INK);
    static const char *lines[] = {"  -", "---", " --"};
    for (int r = 0; r < 3; r++) {
      canvas.setCursor(x - 20, BIKE_Y + r * 8);
      canvas.print(lines[r]);
    }
  }
}

// Normal footer: page squares on the left, optional note, small status on the right.
static void footer(int index, const String &status, const String &note = "") {
  if (status == BIKE_STATUS) {
    bikeFooter(3, 0);
    return;
  }
  dottedH(FOOTER_LINE);
  pageSquares(index);
  font(1);
  int statusW = textWidth(status);
  if (note.length()) text(fit(note, W - 52 - statusW - 10), 52, FOOTER_TEXT_Y, 1);
  textRight(status, W - 4, FOOTER_TEXT_Y, 1);
}

// ---------- screens ----------
static void clearCanvas() {
  canvas.fillScreen(PAPER);
  canvas.setTextWrap(false);
}

void drawOffScreen() {
  clearCanvas();
  const int size = 3;  // 18x24 px per character
  font(size);
  drawAsciiBike((W - 8 * 6 * size) / 2, (H - 3 * 8 * size) / 2, size);
  font(1);
}

// One big pixel number with a label underneath, centred on cx.
// Text at 1.5x the 6x8 font (9x12 px per character): draw it small on a scratch
// canvas, then copy each pixel as a 1- or 2-pixel block. The font only scales by
// whole numbers otherwise (8 px or 16 px tall).
static void text15Centered(const String &s, int cx, int y) {
  static GFXcanvas1 scratch(W, 8);
  scratch.fillScreen(0);
  scratch.setFont(NULL);
  scratch.setTextSize(1);
  scratch.cp437(true);
  scratch.setTextWrap(false);
  scratch.setTextColor(1);
  scratch.setCursor(0, 0);
  scratch.print(s);
  int srcW = min<int>(W, s.length() * 6);
  int x0 = cx - (srcW * 3 / 2) / 2;
  for (int sy = 0; sy < 8; sy++)
    for (int sx = 0; sx < srcW; sx++)
      if (scratch.getPixel(sx, sy))
        canvas.fillRect(x0 + sx * 3 / 2, y + sy * 3 / 2, (sx + 1) * 3 / 2 - sx * 3 / 2,
                        (sy + 1) * 3 / 2 - sy * 3 / 2, INK);
}

// Big number (40 px) + 4 px gap + label (12 px) = 56 px tall block.
static const int STAT_H = 56;
static void bigStat(int cx, int top, const Live &live, int value, const char *label) {
  // label == nullptr while loading (numbers only, the bike rides underneath)
  textCentered(live.valid ? String(value) : String("--"), cx, top, 5);  // 30x40 px digits
  if (label) text15Centered(label, cx, top + 44);
}

void drawStationScreen(int i, const Live &live, const char *status) {
  clearCanvas();
  header(STATIONS[i].name);
  const int colW = W / 3;
  int top = centeredTop(STAT_H);
  bool loading = String(status) == BIKE_STATUS;
  const int NUDGE = 6;  // outer columns pulled slightly toward the middle
  bigStat(colW / 2 + NUDGE, top, live, live.classic, loading ? nullptr : "bikes");
  bigStat(colW + colW / 2, top, live, live.ebikes, loading ? nullptr : "e-bikes");
  bigStat(2 * colW + colW / 2 - NUDGE, top, live, live.docks, loading ? nullptr : "docks");
  skyTop = top + 44;  // free space starts right under the numbers

  String note = "";
  if (live.valid && !live.renting) note = "NOT RENTING";
  else if (live.valid && !live.returning) note = "NO RETURNS";
  footer(i, status, note);
}

// Split text into at most two lines that fit in maxW (current font size).
static void wrapTwoLines(const String &s, int maxW, String &l1, String &l2) {
  l1 = s;
  l2 = "";
  if (textWidth(s) <= maxW) return;
  int cut = -1;
  for (int i = 0; i < (int)s.length(); i++)
    if (s[i] == ' ' && textWidth(s.substring(0, i)) <= maxW) cut = i;
  if (cut < 0) {
    l1 = fit(s, maxW);
    return;
  }
  l1 = s.substring(0, cut);
  l2 = fit(s.substring(cut + 1), maxW);
}

void drawWeatherScreen(int i, const Weather &wx, const char *status) {
  clearCanvas();
  header(WEATHER_TITLE);

  if (!wx.valid) {
    textCentered("no weather yet", W / 2, centeredTop(16), 2);
    footer(i, status);
    return;
  }

  const int leftW = 102;
  const int rx = leftW + 9, rw = W - rx - 3;

  // Work out the block height first so everything can be centred vertically.
  font(2);
  String l1, l2;
  wrapTwoLines(String(wx.desc), rw, l1, l2);
  int rightH = (l2.length() ? 18 : 0) + 22 + 22 + 8;  // conditions + 3 small lines
  int leftH = 60;                                     // big temp (40) + "feels" line
  int top = centeredTop(max(leftH, rightH));

  // Left: big temperature with a degree sign, "feels like" underneath.
  int ltop = top + (max(leftH, rightH) - leftH) / 2;
  font(5);
  String t = String(wx.tempF);
  int tx = leftW / 2 - textWidth(t) / 2;  // digits centred over "feels"; degree hangs right
  text(t, tx, ltop, 5);
  text(DEG, tx + textWidth(t) + 2, ltop, 2);
  textCentered(String("feels ") + wx.feelsF + DEG, leftW / 2, ltop + 52, 1);
  dottedV(leftW + 2, top, top + max(leftH, rightH));

  // Right: conditions (size 2, up to 2 lines), then small details.
  int y = top + (max(leftH, rightH) - rightH) / 2;
  text(l1, rx, y, 2);
  if (l2.length()) text(l2, rx, y += 18, 2);
  y += 22;
  font(1);
  text(String("high ") + wx.highF + DEG + "  low " + wx.lowF + DEG, rx, y, 1);
  String wind = String("wind ") + wx.windMph + " mph " + wx.windDir;
  text(fit(wind, rw), rx, y += 11, 1);
  text(String("humidity ") + wx.humidity + "%", rx, y += 11, 1);

  skyTop = max(ANIM_LINE, top + max(leftH, rightH) + 2);  // below the weather block
  footer(i, status);
}

// Debug: print the picture over serial as hex rows between markers, so a
// computer can turn it into an image (tools/screenshot.py).
void dumpCanvas() {
  Serial.printf("CANVAS-BEGIN %d %d\n", W, H);
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x += 8) {
      uint8_t b = 0;
      for (int k = 0; k < 8; k++)
        if (x + k < W && canvas.getPixel(x + k, y)) b |= 0x80 >> k;
      Serial.printf("%02x", b);
    }
    Serial.println();
  }
  Serial.println("CANVAS-END");
}

// Send OLD + NEW pictures to the (awake) panel and refresh.
// The panel picks each pixel's transition by comparing OLD and NEW. Elecrow's
// EPD_DisplayImage only sends NEW, leaving OLD as leftover memory, which makes
// transitions look scrambled. So we send both.
static void sendRaw(const uint8_t *oldImg, const uint8_t *newImg, bool fast) {
  EPD_WR_REG(0x50);  // same data polarity Elecrow uses for images
  EPD_WR_DATA8(0xD7);
  EPD_WR_REG(0x10);  // OLD picture
  for (int i = 0; i < ALLSCREEN_BYTES; i++) EPD_WR_DATA8(oldImg[i]);
  EPD_WR_REG(0x13);  // NEW picture
  for (int i = 0; i < ALLSCREEN_BYTES; i++) EPD_WR_DATA8(newImg[i]);
  if (fast) lut_DU(); else lut_GC();
  EPD_Update();
}

// fast = quick no-flash waveform (leaves faint ghosting); otherwise full refresh.
static void sendFrame(bool fast) {
  memset(ImageBW, 0x00, ALLSCREEN_BYTES);  // copy canvas -> panel buffer (1 bit = black)
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++)
      if (canvas.getPixel(x, y)) EPD_DrawPoint(MIRROR_X ? (W - 1 - x) : x, y, BLACK);
  sendRaw(previous, ImageBW, fast);
  memcpy(previous, ImageBW, ALLSCREEN_BYTES);
}

// The panel's reset takes ~0.3 s, so we wake it once and keep it awake until
// the board goes to sleep.
static bool panelAwake = false;
static bool ghosted = false;  // fast refreshes since the last full one

static void panelWake() {
  if (!panelAwake) {
    EPD_Init();
    panelAwake = true;
  }
}

void showOnPanel(bool fast) {
  uint32_t t = millis();
  // Reset the panel before every normal update and sleep it afterwards: keeping
  // it powered between full refreshes made transitions look glitchy.
  panelWake();
  sendFrame(fast);
  ghosted = fast;
  if (!fast) {
    EPD_Sleep();
    panelAwake = false;
  }
  Serial.printf("panel: %s refresh in %lu ms\n", fast ? "fast" : "full",
                (unsigned long)(millis() - t));
}

void panelCleanupAndSleep() {
  if (ghosted) {  // one full refresh of the same picture clears fast-refresh ghosts
    panelWake();
    sendRaw(previous, previous, false);
    ghosted = false;
    Serial.println("panel: cleaned up ghosting");
  }
  if (panelAwake) {
    EPD_Sleep();
    panelAwake = false;
  }
}

// ---------- bike animation (runs on the other CPU core while we fetch) ----------
static const size_t CANVAS_BYTES = ((W + 7) / 8) * H;
static uint8_t animBase[CANVAS_BYTES];
static volatile bool animRunning = false;
static SemaphoreHandle_t animDone = nullptr;

static void animTask(void *) {
  uint32_t t0 = millis();
  int frames = 0;
  panelWake();
  for (int x = 3 + BIKE_STEP; animRunning; x += BIKE_STEP) {
    if (x > W) x = -48;  // ride off the right edge, come back from the left
    memcpy(canvas.getBuffer(), animBase, CANVAS_BYTES);
    bikeFooter(x, frames);
    sendFrame(true);
    frames++;
  }
  ghosted = true;
  EPD_Sleep();  // the next normal update starts from a fresh reset
  panelAwake = false;
  Serial.printf("bike: %d frames, %lu ms/frame\n", frames,
                frames ? (unsigned long)((millis() - t0) / frames) : 0UL);
  xSemaphoreGive(animDone);
  vTaskDelete(nullptr);
}

void startBikeAnimation() {
  if (animRunning) return;
  if (!animDone) animDone = xSemaphoreCreateBinary();
  memcpy(animBase, canvas.getBuffer(), CANVAS_BYTES);  // the screen as last drawn
  animRunning = true;
  xTaskCreatePinnedToCore(animTask, "bike", 6144, nullptr, 1, nullptr, 0);
}

void stopBikeAnimation() {
  if (!animRunning) return;
  animRunning = false;
  xSemaphoreTake(animDone, portMAX_DELAY);  // wait for the current frame to finish
}
