// ---------------------------------------------------------------------------
// clock_face.h -- FMA-themed analog clock, adapted from the standalone
// TFT_Clockfma sketch to run as a secondary mode inside the pick & shoot
// camera sketch.
//
// Changes from the standalone version:
//   - No longer includes lv_xiao_round_screen.h / declares its own `tft` --
//     it uses the SAME TFT_eSPI tft object the camera code already owns
//     (declared in the main .ino), so there is only ever one tft instance.
//   - No longer calls tft.init() (already done once in the main setup()).
//   - Sprite is created lazily, the first time clock mode is entered --
//     NOT at boot -- see initClockOnce() / enterClockMode() below. This
//     matters: the camera sketch's own V8 notes found that a full-screen
//     sprite allocation can silently fail once WiFi AP + DNS + web server
//     have already eaten into heap. Creating it on first entry means we
//     can actually detect and react to that (fall back to camera mode)
//     instead of it failing invisibly at boot.
//   - Time source: when timeSynced (set by the camera code's /settime
//     handler) is true, hh/mm/ss are read from the ESP32's system clock
//     via time()/gmtime_r() -- same convention makeFilename() already
//     uses (the phone's JS pre-subtracts its own timezone offset before
//     sending the epoch, so gmtime_r() on that value yields local wall
//     time, not UTC -- keep using gmtime_r(), not localtime_r()).
//     Before the phone has synced, it falls back to the original
//     simulated PRESET_HH/MM/SS counter so the clock still shows
//     *something* rather than a blank/garbage time.
//   - get_touch() / chsc6x_* calls removed entirely -- touch handling for
//     BOTH modes is done once, centrally, in the main .ino via the
//     existing display_is_pressed() (digital TOUCH_INT read), so this
//     file no longer needs its own touch path.
// ---------------------------------------------------------------------------

extern TFT_eSPI tft;       // declared in the main .ino
extern bool timeSynced;    // set true by handleSetTime() once the phone syncs

#ifndef DEG2RAD
#define DEG2RAD 0.0174532925f
#endif

// Software-clock fallback, used only until the phone syncs a real time.
int PRESET_HH = 14;
int PRESET_MM = 47;
int PRESET_SS = 0;
uint32_t simSeconds = 0;
uint32_t targetTime = 0;

#define FMA_BG      TFT_BLACK
#define FMA_RED     0x8800
#define FMA_RED_LT  0xC8A2
#define FMA_GOLD    0xFE47
#define FMA_BRASS   0xB467
#define FMA_CREAM   0xE694

#define CLOCK_CX 120
#define CLOCK_CY 120
#define CLOCK_R  118

// Off-screen buffer -- frame is fully composed here, then pushed to the
// display in one shot, so no intermediate (flashing) states are ever seen.
TFT_eSprite frame = TFT_eSprite(&tft);
bool clockSpriteReady = false; // guards lazy, one-time createSprite() below

// Current hand tip endpoints
int osx = CLOCK_CX, osy = CLOCK_CY - 82;
int omx = CLOCK_CX, omy = CLOCK_CY - 70;
int ohx = CLOCK_CX, ohy = CLOCK_CY - 48;

// ---------------------------------------------------------------------------
//  Draws a hand as a few parallel 1px lines offset perpendicular to its
//  direction, to fake thickness. Draws into the sprite, not the screen.
// ---------------------------------------------------------------------------
void drawThickHandLine(int x0, int y0, int x1, int y1, int thickness, uint16_t color) {
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1) {
        frame.drawLine(x0, y0, x1, y1, color);
        return;
    }
    float px = -dy / len;
    float py =  dx / len;
    int half = thickness / 2;
    for (int o = -half; o <= half; o++) {
        int ox = (int)roundf(px * o);
        int oy = (int)roundf(py * o);
        frame.drawLine(x0 + ox, y0 + oy, x1 + ox, y1 + oy, color);
    }
}

// ---------------------------------------------------------------------------
//  Static face -- bezel, blood-red seal ring, hexagram motif, hour/minute
//  ticks in the FMA palette. Drawn into the sprite, called fresh every tick.
// ---------------------------------------------------------------------------
void draw_face_static() {
    frame.fillScreen(FMA_BG);

    frame.fillCircle(CLOCK_CX, CLOCK_CY, CLOCK_R,      FMA_GOLD);
    frame.fillCircle(CLOCK_CX, CLOCK_CY, CLOCK_R - 6,  FMA_BRASS);
    frame.fillCircle(CLOCK_CX, CLOCK_CY, CLOCK_R - 10, FMA_BG);

    frame.drawCircle(CLOCK_CX, CLOCK_CY, CLOCK_R - 16, FMA_RED);
    frame.drawCircle(CLOCK_CX, CLOCK_CY, CLOCK_R - 17, FMA_RED);

    float ringR = CLOCK_R - 30;
    float upX[3], upY[3], dnX[3], dnY[3];
    for (int i = 0; i < 3; i++) {
        float angUp = -90 + i * 120;
        upX[i] = CLOCK_CX + ringR * cosf(angUp * DEG2RAD);
        upY[i] = CLOCK_CY + ringR * sinf(angUp * DEG2RAD);
        float angDn = 90 + i * 120;
        dnX[i] = CLOCK_CX + ringR * cosf(angDn * DEG2RAD);
        dnY[i] = CLOCK_CY + ringR * sinf(angDn * DEG2RAD);
    }
    frame.drawCircle(CLOCK_CX, CLOCK_CY, ringR, FMA_RED_LT);
    for (int i = 0; i < 3; i++) {
        int j = (i + 1) % 3;
        frame.drawLine(upX[i], upY[i], upX[j], upY[j], FMA_RED_LT);
        frame.drawLine(dnX[i], dnY[i], dnX[j], dnY[j], FMA_RED);
    }
    for (int i = 0; i < 3; i++) {
        frame.fillCircle(upX[i], upY[i], 3, FMA_GOLD);
        frame.fillCircle(dnX[i], dnY[i], 3, FMA_GOLD);
    }

    for (int i = 0; i < 12; i++) {
        float ang = i * 30;
        float rOuter = CLOCK_R - 12;
        float rInner = (i % 3 == 0) ? CLOCK_R - 26 : CLOCK_R - 20;
        float x0 = CLOCK_CX + rOuter * cosf((ang - 90) * DEG2RAD);
        float y0 = CLOCK_CY + rOuter * sinf((ang - 90) * DEG2RAD);
        float x1 = CLOCK_CX + rInner * cosf((ang - 90) * DEG2RAD);
        float y1 = CLOCK_CY + rInner * sinf((ang - 90) * DEG2RAD);
        uint16_t col = (i % 3 == 0) ? FMA_GOLD : FMA_BRASS;
        frame.drawLine(x0, y0, x1, y1, col);
    }
    for (int i = 0; i < 60; i++) {
        if (i % 5 == 0) continue;
        float ang = i * 6;
        float rOuter = CLOCK_R - 12;
        float rInner = CLOCK_R - 16;
        float x0 = CLOCK_CX + rOuter * cosf((ang - 90) * DEG2RAD);
        float y0 = CLOCK_CY + rOuter * sinf((ang - 90) * DEG2RAD);
        float x1 = CLOCK_CX + rInner * cosf((ang - 90) * DEG2RAD);
        float y1 = CLOCK_CY + rInner * sinf((ang - 90) * DEG2RAD);
        frame.drawLine(x0, y0, x1, y1, FMA_BRASS);
    }
}

// ---------------------------------------------------------------------------
// One-time init: allocate the sprite (lazily, on first entry to clock mode --
// NOT at boot) and draw the first face so the screen isn't blank on entry.
// Returns false if the sprite allocation failed, so the caller can bail
// back to camera mode instead of showing a broken/blank screen.
// ---------------------------------------------------------------------------
bool initClockOnce() {
    if (clockSpriteReady) return true;

    frame.setColorDepth(8);
    if (!frame.createSprite(240, 240)) {
        Serial.println("CLOCK SPRITE ALLOC FAILED -- staying in camera mode");
        return false;
    }
    clockSpriteReady = true;

    simSeconds = (uint32_t)PRESET_HH * 3600UL + (uint32_t)PRESET_MM * 60UL + (uint32_t)PRESET_SS;
    targetTime = millis(); // force an immediate first draw on entry

    draw_face_static();
    frame.pushSprite(0, 0);
    return true;
}

// ---------------------------------------------------------------------------
//  Hands -- full face + hands composed in the off-screen sprite every tick,
//  then pushed to the display in one atomic write. No flashing, no erase
//  artifacts. Call this every loop() iteration while in clock mode; it
//  internally paces itself to once per second.
// ---------------------------------------------------------------------------
void draw_clock_time() {
    if (targetTime > millis()) return;
    targetTime = millis() + 1000;

    int hh, mm, ss;

    if (timeSynced) {
        // Phone has synced via /settime -- read the real system clock.
        // gmtime_r() (not localtime_r()) matches makeFilename()'s existing
        // convention, since the phone's JS already pre-subtracts its own
        // timezone offset before sending the epoch.
        time_t now;
        time(&now);
        struct tm timeinfo;
        gmtime_r(&now, &timeinfo);
        hh = timeinfo.tm_hour;
        mm = timeinfo.tm_min;
        ss = timeinfo.tm_sec;
    } else {
        // No sync yet -- fall back to the original simulated counter.
        simSeconds = (simSeconds + 1) % 86400UL;
        hh = (simSeconds / 3600) % 24;
        mm = (simSeconds / 60) % 60;
        ss = simSeconds % 60;
    }

    int sdeg = ss * 6;
    int mdeg = mm * 6 + (int)(sdeg * 0.01666667f);
    int hdeg = (hh % 12) * 30 + (int)(mdeg * 0.0833333f);

    float hx = cosf((hdeg - 90) * DEG2RAD);
    float hy = sinf((hdeg - 90) * DEG2RAD);
    float mx = cosf((mdeg - 90) * DEG2RAD);
    float my = sinf((mdeg - 90) * DEG2RAD);
    float sx = cosf((sdeg - 90) * DEG2RAD);
    float sy = sinf((sdeg - 90) * DEG2RAD);

    ohx = (int)(hx * 48 + CLOCK_CX);
    ohy = (int)(hy * 48 + CLOCK_CY);
    omx = (int)(mx * 70 + CLOCK_CX);
    omy = (int)(my * 70 + CLOCK_CY);
    osx = (int)(sx * 82 + CLOCK_CX);
    osy = (int)(sy * 82 + CLOCK_CY);

    draw_face_static();

    drawThickHandLine(CLOCK_CX, CLOCK_CY, ohx, ohy, 6, FMA_GOLD);
    drawThickHandLine(CLOCK_CX, CLOCK_CY, omx, omy, 4, FMA_BRASS);
    drawThickHandLine(CLOCK_CX, CLOCK_CY, osx, osy, 2, FMA_RED_LT);

    frame.fillCircle(CLOCK_CX, CLOCK_CY, 4, FMA_GOLD);
    frame.fillCircle(CLOCK_CX, CLOCK_CY, 2, FMA_RED_LT);

    char buf[9];
    sprintf(buf, "%02d:%02d:%02d", hh, mm, ss);
    frame.setTextSize(1);
    frame.setTextDatum(TFT_TRANSPARENT);
    frame.setTextColor(FMA_CREAM, FMA_BG);
    frame.drawString(buf, CLOCK_CX - 20, CLOCK_CY + 42);

    // Small "not synced yet" indicator so it's visually obvious the time
    // shown is only the simulated fallback, not the phone's real clock.
    if (!timeSynced) {
        frame.setTextColor(FMA_RED_LT, FMA_BG);
        frame.drawString("(unsynced)", CLOCK_CX - 26, CLOCK_CY + 56);
    }

    frame.pushSprite(0, 0);
}
