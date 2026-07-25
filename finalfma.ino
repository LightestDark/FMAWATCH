/*
 * XIAO ESP32S3 + Round Display — Pick & Shoot Camera
 * Base camera code adapted from Seeed Studio's example (MRovai @02June23)
 *
 * V13 changes (battery logic overhaul — this round):
 *   - CALIBRATION NOW RUNS UNDER REAL LOAD. The CALIBRATE_BATTERY block
 *     moved from the very top of setup() to AFTER camera+WiFi/webserver
 *     init, and now actively cycles camera_fb_get()/return() plus
 *     services DNS/HTTP while it logs, so the mV values you read off
 *     the Serial Monitor reflect the battery under the kind of load it
 *     sees in normal use (camera + WiFi both live), not an idle board.
 *     This is a COMPILE-TIME flag (#if, not if) -- flip it true, flash,
 *     record your two numbers, flip it back to false, plug the numbers
 *     into BATTERY_DEFICIT_VOL/BATTERY_FULL_VOL below, reflash. When
 *     false the whole block compiles out to nothing, so leaving this
 *     in the shipped firmware costs zero runtime/battery -- no need to
 *     strip it out later.
 *   - ADDED BATTERY_MAX_PLAUSIBLE_MV ceiling check alongside the
 *     existing floor check. Previously only implausibly-LOW readings
 *     (disconnected battery, bad contact) were caught and held at the
 *     last good value; implausibly-HIGH readings (e.g. KE switch in
 *     the wrong position, letting D0 float toward 3.3V) sailed right
 *     past BATTERY_FULL_VOL and got clamped to a confident-looking
 *     100%. Now both directions are guarded.
 *   - ADDED captureInProgress GUARD so updateBattery() skips sampling
 *     entirely while a high-res capture is running. The capture burst
 *     (camera reinit + 20 warm-up frames + JPEG write) is a real
 *     current-draw spike for a 500mAh 1S pack and was sagging the
 *     voltage reading right as it got sampled, which the EMA would
 *     then treat as a real discharge event rather than transient sag.
 *   - Everything else (20-sample averaging, EMA smoothing at α=0.2,
 *     the low-battery hysteresis latch) is unchanged -- it was already
 *     sound.
 *
 * V12 changes (font reverted back to the built-in pixel font,
 * everything else from V11 kept):
 *   - Removed the FreeSerif/GFXFF free-font stuff entirely (no more
 *     setFreeFont() calls, no Fonts/GFXFF includes, no GFXFF define).
 *     showWiFiInfoOnScreen() and showCaptureFeedback() are back to the
 *     plain built-in font via setTextSize(2)/(1), same as the original
 *     code -- just with the colours/content below still applied.
 *   - Web gallery page's font-family reverted back to the original
 *     plain sans-serif stack (no more FreeSerif fallback chain).
 *
 * V11 changes (colours + content -- still in effect):
 *   - New colours defined: COLOR_DBC57F (#DBC57F, a warm gold) and
 *     COLOR_A45A5B (#A45A5B, a muted rose/mauve).
 *   - IP/WiFi screen (showWiFiInfoOnScreen): now shows ONLY the IP
 *     address as the big headline text, and "Wifi password: capture1234"
 *     as the small subtext underneath -- both in COLOR_DBC57F. The old
 *     "Connect WiFi:" / SSID lines and the "go to: http://..." fallback
 *     line were removed, since the requested layout only wanted the IP
 *     (big) + password line (small). NOTE: the SSID (XIAO_RoundCam) is
 *     no longer shown on screen anywhere -- say the word if you want it
 *     back in there somewhere.
 *   - Capture-feedback screen (showCaptureFeedback): "PHOTO SAVED" /
 *     filename / "CAPTURE FAILED" text recoloured to COLOR_DBC57F. The
 *     green roundel behind the checkmark (previously TFT_DARKGREEN fill
 *     + TFT_GREEN ring) recoloured to COLOR_A45A5B. The white checkmark
 *     strokes themselves and the red "failed" roundel are unchanged
 *     since only the green parts were mentioned.
 *   - Splash screen: NOT touched, per instructions.
 *   - Low-battery warning screen and the tiny battery-% overlay: NOT
 *     touched -- they weren't one of the three named areas.
 *
 * V10 changes:
 *   - Splash image's bright red background recoloured to exactly
 *     #660000 (preserving the original anti-aliased edges around the
 *     black line art), and the whole splash rotated 90° clockwise.
 *     Regenerated splash_image.h to match.
 *   - COLOR_DARK_CRIMSON changed from an approximate dark crimson to
 *     exactly #660000 (0x6000 in RGB565), so the splash background and
 *     the IP/capture-feedback screen backgrounds are now identical.
 *
 * V9 changes:
 *   - Added a boot splash screen: shows the supplied 240x240 artwork
 *     (see splash_image.h, generated from the uploaded PNG) for ~2.5s
 *     right after the panel initialises, THEN falls through to SD/WiFi
 *     setup and the IP screen exactly as before -- nothing else about
 *     the flow changed.
 *   - The WiFi/IP screen and the capture-feedback (PHOTO SAVED /
 *     CAPTURE FAILED) screen backgrounds changed from black to a dark
 *     crimson red (COLOR_DARK_CRIMSON, near the top of the file --
 *     change that one hex value if you want a different shade). The
 *     low-battery screen was left black since it wasn't mentioned.
 *
 * V8 changes:
 *   - Boot WiFi-info screen was going solid black. Cause: it was drawn
 *     into a full 240x240 TFT_eSprite (115KB) then pushRotated() --
 *     that allocation landed right after the WiFi AP/DNS/web server had
 *     already eaten into free heap and was silently failing. Replaced
 *     with a much simpler approach: temporarily flip tft.setRotation()
 *     to 1 for the duration of drawing the screen, then straight back
 *     to 0. Safe because this screen (and the low-battery and capture
 *     feedback screens, now also rotated the same way) are never shown
 *     while the live camera feed is being pushed to the display at the
 *     same time -- see beginRotatedScreen()/endRotatedScreen().
 *   - Battery % overlay (sprite-based) was working correctly and is
 *     unchanged.
 *   - Slight green tint on stills: forced AWB to reset and reconverge
 *     fresh in captureHighResPhoto() instead of carrying over stale
 *     gain state from preview mode; warm-up frames bumped 15 -> 20.
 *
 * V7 changes:
 *   1. BOOT "Connect WiFi" SCREEN ROTATED 90°
 *      - Drawn into an off-screen TFT_eSprite (normal, upright text),
 *        then pushed to the panel with spr.pushRotated(90) around the
 *        screen centre. This is a pure display-side rotation, so it
 *        can't touch the camera feed at all.
 *   2. BATTERY % OVERLAY ROTATED 90° CLOCKWISE ABOUT SCREEN CENTRE
 *      - Same sprite + pushRotated() technique, just with a small
 *        text-sized sprite instead of a full-screen one. The sprite's
 *        pivot is offset so the *un-rotated* text would sit exactly
 *        where it used to (top-centre); pushRotated(90) then rotates
 *        both the glyphs and their position 90° clockwise around the
 *        display centre in one step. See BATT_SCREEN_OFFSET_X/Y below
 *        if you want to nudge the final position.
 *      - CAMERA LIVE PREVIEW IS UNTOUCHED. It still uses only the
 *        flipCameraFrame() software remap (CAM_TRANSPOSE) exactly as
 *        before — tft.setRotation(0) is never touched again.
 *   3. UPSIDE-DOWN STILL PHOTOS FIXED
 *      - The JPEG stills (and therefore the web-gallery thumbnails,
 *        which are just that same JPEG) were coming out upside-down
 *        because nothing corrected the sensor's physical mount for
 *        full-res JPEG captures — the old code only ever remapped the
 *        240x240 RGB565 *preview* buffer in software.
 *      - Fixed at the sensor level with the OV-sensor's own hardware
 *        set_vflip()/set_hmirror() registers, applied ONLY when
 *        capturing a still (stillMode flag), so the working preview
 *        path is completely unaffected.
 *      - Start with STILL_VFLIP true / STILL_HMIRROR false. If photos
 *        now come out right-side-up but left-right mirrored, flip
 *        STILL_HMIRROR to true instead.
 *   4. DARK / UNDEREXPOSED STILLS FIXED
 *      - Root cause: switching the sensor from the fast 240x240
 *        preview mode to full UXGA still mode resets the auto-exposure
 *        pipeline, and the old code only grabbed 5 warm-up frames at
 *        100ms — not enough time for AEC/AGC to converge on the new
 *        frame size/rate, so the very first "real" frame was still
 *        using leftover preview-exposure settings (too dark).
 *        Warm-up bumped to 15 frames @ 120ms, and stills now get a
 *        brighter ae_level bias and a higher gain ceiling than preview
 *        (preview settings unchanged).
 *      - STILL_JPEG_QUALITY dropped from 8 to 4 (0-63 scale, LOWER =
 *        higher quality) for close-to-max image quality. 0 itself is
 *        not recommended — huge files and some sensors are flaky at
 *        the extreme.
 *
 * V6 changes (previous round):
 *   - ROTATION REVERTED to setRotation(0) -- Seeed's own tested default
 *     for this exact panel. On a square 240x240 round display, rotation
 *     values 1/3 apply a row/column transpose (not a clean 180 flip),
 *     which is what caused the mirroring + text moving to the wrong
 *     spot last time. Camera image orientation is now corrected in
 *     SOFTWARE (buffer flip), completely decoupled from the TFT's own
 *     rotation register -- so text position is stable and predictable
 *     no matter how the camera flip flags below are set.
 *   - FLIP_CAMERA_VERTICAL / MIRROR_CAMERA_HORIZONTAL: two independent
 *     toggles below, tune these to get the live view right without
 *     touching rotation again.
 *   - Long blocking delay() calls during capture-feedback / low-battery
 *     screens now periodically service the DNS + web server so a
 *     phone's captive-portal probe doesn't silently time out if it
 *     lands during one of those screens.
 *   - AP URL now also printed directly on the TFT at boot as a fallback
 *     -- auto-popup on some Android/iOS versions is genuinely not
 *     100% guaranteed (some run the check over HTTPS, which can't be
 *     intercepted), so this gives a no-typing fallback either way.
 *
 * V5 changes:
 *   1. BATTERY READING FIX -- CALIBRATE_BATTERY mode, EMA smoothing,
 *      "reading looks invalid" guard.
 *   2. SCREEN ORIENTATION FIX (superseded by V6 above).
 *   3. CAPTIVE PORTAL FIX -- real HTTP 302 redirects for the OS probe
 *      URLs so the "Sign in to network" popup actually triggers.
 * ---------------------------------------------------------------------
*/

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <SPI.h>
#include "esp_camera.h"
#include "FS.h"
#include "SD.h"
#include "SPI.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <time.h>
#include "esp_heap_caps.h"
#include "splash_image.h" // 240x240 RGB565 boot splash -- generated from the uploaded artwork

// Background colour for the boot/IP screen and the capture-feedback
// screen -- exactly #660000, matching the splash image's background.
#define COLOR_DARK_CRIMSON 0x6000

// New text/accent colours (frontend-only change):
//   COLOR_DBC57F -- exactly #DBC57F (warm gold), used for the IP
//                   address text and the capture-feedback text.
//   COLOR_A45A5B -- exactly #A45A5B (muted rose), used for the green
//                   roundel behind the checkmark on the "photo saved"
//                   screen.
// Both are RGB565 conversions of the requested 24-bit hex codes (TFT
// panel is 16-bit colour, so this is the closest representable value).
#define COLOR_DBC57F 0xDE2F
#define COLOR_A45A5B 0xA2CB

#define CAMERA_MODEL_XIAO_ESP32S3 // Has PSRAM
#define TOUCH_INT D7

#define SD_CS_PIN D2 // XIAO Round Display SD Card Reader

#include "camera_pins.h"

// ---------------------------------------------------------------------
// Camera physical mount correction -- independent of TFT rotation.
// Pick exactly one CAMERA_ORIENTATION value below; each corresponds to
// one of the 8 possible ways a sensor can be mounted relative to the
// panel. Change ONLY this line if the LIVE PREVIEW still isn't right.
// (This only affects the 240x240 preview buffer -- see STILL_VFLIP /
// STILL_HMIRROR further down for the separate still-photo fix.)
//
//   CAM_NORMAL            no change
//   CAM_MIRROR_H          flip left-right only
//   CAM_MIRROR_V          flip upside-down only
//   CAM_ROTATE_180        upside-down AND mirrored (both at once)
//   CAM_ROTATE_90_CW      rotate 90 clockwise, no mirror
//   CAM_ROTATE_90_CCW     rotate 90 counter-clockwise, no mirror
//   CAM_TRANSPOSE         rotate 90 clockwise + mirror left-right
//   CAM_ANTI_TRANSPOSE    rotate 90 counter-clockwise + mirror left-right
// ---------------------------------------------------------------------
enum CameraOrientation {
  CAM_NORMAL, CAM_MIRROR_H, CAM_MIRROR_V, CAM_ROTATE_180,
  CAM_ROTATE_90_CW, CAM_ROTATE_90_CCW, CAM_TRANSPOSE, CAM_ANTI_TRANSPOSE
};
#define CAMERA_ORIENTATION CAM_TRANSPOSE

// Scratch buffer for the orientation remap -- allocated once from PSRAM
// in setup() (240x240x2 bytes = ~112KB, cheap on the S3's PSRAM).
uint16_t* cameraFlipBuffer = nullptr;

// ---------------------------------------------------------------------
// Still-photo orientation fix (item 3). Applied via the sensor's own
// hardware vflip/hmirror registers, ONLY while capturing a still --
// the live preview above is completely untouched by these.
// Start with VFLIP true / HMIRROR false. If a fresh photo comes out
// right-side-up but mirrored left-right, set HMIRROR to true instead.
// ---------------------------------------------------------------------
#define STILL_VFLIP   true
#define STILL_HMIRROR false

// ---------------------------------------------------------------------
// COMPILE-TIME calibration switch. Set to true, flash, open Serial
// Monitor @ 115200. This now runs AFTER camera+WiFi/webserver init and
// actively cycles frame grabs + services DNS/HTTP while it logs, so
// the mV values you read reflect the battery under real operating
// load (camera streaming + WiFi AP both active), not an idle board.
//
// Let it run through a realistic session: log the mV value right
// after a fresh full charge (rest ~5 min unplugged first) for
// BATTERY_FULL_VOL, and again near where you want "0%" to trigger for
// BATTERY_DEFICIT_VOL. Then set this back to false, hardcode the two
// numbers below, and reflash -- that's the version that stays on the
// device. When false, this whole block compiles out to nothing, so
// leaving the code in permanently costs no runtime or battery.
// ---------------------------------------------------------------------
#define CALIBRATE_BATTERY false

// ---------------------------------------------------------------------
// WiFi Access Point + captive portal + web file browser + phone-time-sync
// ---------------------------------------------------------------------
const char* AP_SSID = "XIAO_RoundCam";
const char* AP_PASSWORD = "capture1234"; // WPA2 requires 8+ characters
WebServer server(80);
DNSServer dnsServer;
const byte DNS_PORT = 53;
bool timeSynced = false;
IPAddress apIP; // set in startWiFiServer(), used for the captive redirect

// Round display dimensions (live preview only)
const int camera_width = 240;
const int camera_height = 240;

// Still-capture resolution.
#define STILL_FRAMESIZE FRAMESIZE_UXGA
#define STILL_JPEG_QUALITY 4   // 0-63, LOWER number = HIGHER quality/larger file
                                // (was 8; dropped to 4 for close-to-max quality --
                                // avoid going all the way to 0, huge files / some
                                // sensors get flaky at the extreme)

// File Counter
int imageCount = 1;
bool camera_sign = false;
bool sd_sign = false;

// Touch debounce / capture cooldown
unsigned long lastCaptureTime = 0;
const unsigned long CAPTURE_COOLDOWN_MS = 1500;

TFT_eSPI tft = TFT_eSPI();

// ---------------------------------------------------------------------
// Secondary mode: FMA clock. Long-press toggles between camera and
// clock; short tap still takes a photo (camera mode only). See
// handleTouchAndMode() / toggleMode() further down, and clock_face.h
// for the clock rendering itself.
// ---------------------------------------------------------------------
enum AppMode { MODE_CAMERA, MODE_CLOCK };
AppMode appMode = MODE_CAMERA;

#include "clock_face.h"

// ---------------------------------------------------------------------
// Battery monitoring (KE switch: both A0 + D6 switches ON)
//
// *** THESE TWO VALUES ARE PER-PACK CONSTANTS -- FIND THEM ONCE VIA
// *** CALIBRATE_BATTERY ABOVE, THEN LEAVE THEM ALONE. Recalibrate only
// *** if you switch to a different physical battery/pack.
// ---------------------------------------------------------------------
#define NUM_ADC_SAMPLE 20
#define BATTERY_DEFICIT_VOL 1500   // raw mV on D0 at your "empty" cutoff -- MEASURE THIS
#define BATTERY_FULL_VOL 1920     // raw mV on D0 at full charge -- MEASURE THIS

// Readings outside this window are treated as garbage rather than
// trusted. Floor catches disconnected/floating-low. Ceiling catches
// the KE switch being in the wrong position (D0 floating high, e.g.
// toward 3.3V) or a bad connection reading nonsense-high -- without
// this, an implausibly-high reading would sail past BATTERY_FULL_VOL
// and get silently clamped to a confident 100%.
#define BATTERY_MIN_PLAUSIBLE_MV 300
#define BATTERY_MAX_PLAUSIBLE_MV (BATTERY_FULL_VOL + 200)

const unsigned long BATTERY_CHECK_INTERVAL_MS = 5000;
unsigned long lastBatteryCheck = 0;
float batteryPercentSmoothed = 100.0;
int32_t batteryPercent = 100;

const float BATTERY_SMOOTHING_ALPHA = 0.2;

const int32_t LOW_BATTERY_THRESHOLD = 15;   // show warning below this
const int32_t LOW_BATTERY_RECOVER   = 20;   // must climb back above this to re-arm
bool lowBatteryLatched = false;

// Set true for the duration of a high-res capture (camera reinit + 20
// warm-up frames + JPEG write) -- a real current-draw spike on a
// 500mAh 1S pack. updateBattery() skips sampling while this is set so
// the EMA never ingests a load-sag reading as if it were a genuine
// discharge event.
volatile bool captureInProgress = false;

// ---------------------------------------------------------------------
// Battery overlay text geometry (item 2).
// BATT_SCREEN_OFFSET_X/Y describe where the text would sit, relative to
// the SCREEN CENTRE, before rotation -- (0, -114) reproduces the old
// top-centre position (screen (120,6) when centre is (120,120)).
// pushRotated(90) then rotates that position (and the glyphs) 90
// degrees clockwise around the screen centre. Nudge these two numbers
// if the final on-screen position isn't quite where you want it.
// ---------------------------------------------------------------------
const int BATT_SPR_W = 50;
const int BATT_SPR_H = 18;
const int BATT_SCREEN_OFFSET_X = 0;
const int BATT_SCREEN_OFFSET_Y = -114;

// Returns raw averaged millivolts on D0 (no percent conversion).
int32_t battery_raw_mv(void) {
  int32_t mvolts = 0;
  for (int8_t i = 0; i < NUM_ADC_SAMPLE; i++) {
    mvolts += analogReadMilliVolts(D0);
  }
  mvolts /= NUM_ADC_SAMPLE;
  return mvolts;
}

int32_t battery_level_percent(void) {
  int32_t mvolts = battery_raw_mv();

  if (mvolts < BATTERY_MIN_PLAUSIBLE_MV || mvolts > BATTERY_MAX_PLAUSIBLE_MV) {
    Serial.printf("[battery] implausible reading (%ld mV) -- ignoring, holding last value\n", (long)mvolts);
    return batteryPercent;
  }

  int32_t level = (mvolts - BATTERY_DEFICIT_VOL) * 100 / (BATTERY_FULL_VOL - BATTERY_DEFICIT_VOL);
  level = (level < 0) ? 0 : ((level > 100) ? 100 : level);
  return level;
}

// ---------------------------------------------------------------------
// Temporarily rotates the panel 90° for a full-screen text/graphics
// screen (boot WiFi info, low battery warning, capture feedback), then
// puts it straight back to 0 before returning. Safe because none of
// those three screens are ever shown while the camera feed is being
// pushed to the display at the same time -- they're all blocking,
// one-at-a-time screens, so there's no risk of the live feed (which
// must stay on rotation 0, see the setup() comment) getting rotated.
// This replaces an earlier attempt that drew each screen into a
// full-screen (240x240) TFT_eSprite and pushRotated() it -- that
// large a sprite allocation was landing right after the WiFi AP + web
// server + DNS server had already eaten into free heap, which was
// silently failing and leaving the screen black. Plain rotation avoids
// that allocation entirely, so it's simpler and more reliable here.
// If the direction ends up backwards (90° the wrong way), change the
// "1" in both functions to "3".
// ---------------------------------------------------------------------
void beginRotatedScreen() {
  tft.setRotation(1);
}
void endRotatedScreen() {
  tft.setRotation(0); // back to the live-feed rotation
}

// Small full-screen warning, shown once when crossing below threshold.
void showLowBatteryWarning() {
  beginRotatedScreen();

  tft.fillScreen(TFT_BLACK);
  int cx = camera_width / 2;
  int cy = camera_height / 2;

  tft.fillCircle(cx, cy, 34, TFT_MAROON);
  tft.drawCircle(cx, cy, 34, TFT_RED);

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2);
  tft.drawString("LOW BATTERY", cx, cy + 55);

  tft.setTextSize(1);
  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  char buf[16];
  snprintf(buf, sizeof(buf), "%d%% remaining", (int)batteryPercent);
  tft.drawString(buf, cx, cy + 78);

  endRotatedScreen(); // back to normal before the live feed resumes

  unsigned long pauseStart = millis();
  while (millis() - pauseStart < 2000) {
    dnsServer.processNextRequest();
    server.handleClient();
    delay(10);
  }
}

// Called every loop() iteration -- only actually samples every few seconds,
// and skips entirely while a capture burst is in progress (see
// captureInProgress above) so a transient load-sag reading never gets
// averaged into the smoothed percentage.
void updateBattery() {
  if (millis() - lastBatteryCheck < BATTERY_CHECK_INTERVAL_MS) return;
  if (captureInProgress) return;
  lastBatteryCheck = millis();

  int32_t rawMv = battery_raw_mv();
  Serial.printf("[battery] raw D0 = %ld mV\n", (long)rawMv);

  int32_t rawPercent = battery_level_percent();

  batteryPercentSmoothed = (BATTERY_SMOOTHING_ALPHA * rawPercent)
                          + ((1.0 - BATTERY_SMOOTHING_ALPHA) * batteryPercentSmoothed);
  batteryPercent = (int32_t)(batteryPercentSmoothed + 0.5);

  if (!lowBatteryLatched && batteryPercent < LOW_BATTERY_THRESHOLD) {
    lowBatteryLatched = true;
    showLowBatteryWarning();
  } else if (lowBatteryLatched && batteryPercent > LOW_BATTERY_RECOVER) {
    lowBatteryLatched = false;
  }
}

// ---------------------------------------------------------------------
// Battery % overlay -- rotated 90 degrees clockwise about the display
// centre (item 2). Drawn upright into a small off-screen sprite, then
// pushRotated() rotates both the text and its position in one step.
// The camera live preview is untouched by this -- it's a completely
// separate draw call after tft.pushColors() in loop().
// ---------------------------------------------------------------------
void drawBatteryOverlay() {
  static TFT_eSprite battSpr = TFT_eSprite(&tft);
  static bool battSprReady = false;
  if (!battSprReady) {
    battSpr.createSprite(BATT_SPR_W, BATT_SPR_H);
    battSprReady = true;
  }

  battSpr.fillSprite(TFT_BLACK);
  battSpr.setTextDatum(MC_DATUM);
  battSpr.setTextColor(lowBatteryLatched ? TFT_RED : TFT_WHITE, TFT_BLACK);
  battSpr.setTextSize(1);
  char buf[8];
  snprintf(buf, sizeof(buf), "%d%%", (int)batteryPercent);
  battSpr.drawString(buf, BATT_SPR_W / 2, BATT_SPR_H / 2);

  // Sprite-local pivot = (content centre) - (desired offset from
  // screen centre). See the constants above for the geometry.
  battSpr.setPivot(BATT_SPR_W / 2 - BATT_SCREEN_OFFSET_X,
                    BATT_SPR_H / 2 - BATT_SCREEN_OFFSET_Y);

  battSpr.pushRotated(90); // tft.setPivot() was set once in setup()
}

// ---------------------------------------------------------------------
// Remaps the 240x240 RGB565 preview frame per CAMERA_ORIENTATION above.
// Fully separate from tft.setRotation() and from the battery/boot-screen
// sprite rotation -- this is untouched from before, per the "don't
// rotate the live feed" instruction.
// ---------------------------------------------------------------------
void flipCameraFrame(uint16_t* px, int w, int h) {
  if (CAMERA_ORIENTATION == CAM_NORMAL) return;
  if (cameraFlipBuffer == nullptr) return; // allocation failed -- skip safely

  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      int dstX, dstY;
      switch (CAMERA_ORIENTATION) {
        case CAM_MIRROR_H:       dstX = w - 1 - x; dstY = y;         break;
        case CAM_MIRROR_V:       dstX = x;         dstY = h - 1 - y; break;
        case CAM_ROTATE_180:     dstX = w - 1 - x; dstY = h - 1 - y; break;
        case CAM_ROTATE_90_CW:   dstX = h - 1 - y; dstY = x;         break;
        case CAM_ROTATE_90_CCW:  dstX = y;         dstY = w - 1 - x; break;
        case CAM_TRANSPOSE:      dstX = y;         dstY = x;         break;
        case CAM_ANTI_TRANSPOSE: dstX = h - 1 - y; dstY = w - 1 - x; break;
        default:                 dstX = x;         dstY = y;         break;
      }
      cameraFlipBuffer[dstY * w + dstX] = px[y * w + x];
    }
  }
  memcpy(px, cameraFlipBuffer, (size_t)w * h * sizeof(uint16_t));
}

// ---------------------------------------------------------------------
// SD card write file
// ---------------------------------------------------------------------
void writeFile(fs::FS &fs, const char * path, uint8_t * data, size_t len){
    Serial.printf("Writing file: %s\n", path);
    File file = fs.open(path, FILE_WRITE);
    if(!file){
        Serial.println("Failed to open file for writing");
        return;
    }
    if(file.write(data, len) == len){
        Serial.println("File written");
    } else {
        Serial.println("Write failed");
    }
    file.close();
}

bool display_is_pressed(void)
{
    if(digitalRead(TOUCH_INT) != LOW) {
        delay(3);
        if(digitalRead(TOUCH_INT) != LOW)
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------
// Mode switching. Entering clock mode lazily allocates its sprite (see
// initClockOnce() in clock_face.h) -- if that allocation fails (e.g. not
// enough free heap once WiFi/AP/DNS/webserver/camera buffers are all
// already up), we simply stay in camera mode rather than showing a
// broken screen.
// ---------------------------------------------------------------------
void enterClockMode() {
    if (!initClockOnce()) return; // alloc failed -- stay in camera mode
    tft.setRotation(1);           // clock's own tested orientation
    appMode = MODE_CLOCK;
}

void exitClockMode() {
    tft.setRotation(0);           // restore the live-feed rotation
    appMode = MODE_CAMERA;
}

void toggleMode() {
    if (appMode == MODE_CAMERA) enterClockMode();
    else                        exitClockMode();
}

// ---------------------------------------------------------------------
// Shared touch classifier for both modes. Classifies the WHOLE gesture
// once it's truly over, from a single measured hold duration.
//
// IMPORTANT: this touch controller's TOUCH_INT line pulses/chatters
// while a finger is held down rather than staying at one steady level
// (observed: ~76-100ms blips throughout a single continuous real-world
// press). A naive "reset the timer on every release" approach treats
// each blip as a separate short tap, which is exactly the bug reported
// -- a genuine long-press was being read as a string of short taps.
//
// Fix: a release doesn't immediately end the gesture. It starts a
// short grace window (CHATTER_GRACE_MS) -- if the finger re-presses
// before that window elapses, we treat it as the SAME gesture and keep
// the original touchStart. Only a release with no re-press for the
// full grace window counts as the gesture actually ending, and THAT is
// when we classify tap-vs-long-press against the total held duration.
//   - held < LONG_PRESS_MS (camera mode only) -> requests a photo capture
//   - held >= LONG_PRESS_MS (either mode)      -> toggles camera <-> clock
// ---------------------------------------------------------------------
const unsigned long LONG_PRESS_MS = 500;
const unsigned long CHATTER_GRACE_MS = 300; // was 200 -- widened to also cover the clock's
                                             // once-a-second render+push briefly blocking loop()

enum TouchGestureState { TOUCH_IDLE, TOUCH_HELD, TOUCH_GRACE };
TouchGestureState touchState = TOUCH_IDLE;
unsigned long touchStart = 0;   // when the (possibly multi-blip) gesture began
unsigned long releaseTime = 0;  // when the most recent blip released
bool captureRequested = false;

void handleTouchAndMode() {
    bool pressed = display_is_pressed();
    unsigned long now = millis();

    switch (touchState) {
        case TOUCH_IDLE:
            if (pressed) {
                touchState = TOUCH_HELD;
                touchStart = now;
            }
            break;

        case TOUCH_HELD:
            if (!pressed) {
                touchState = TOUCH_GRACE;
                releaseTime = now;
            }
            break;

        case TOUCH_GRACE:
            if (pressed) {
                touchState = TOUCH_HELD; // re-pressed within the grace window -- same gesture
            } else if (now - releaseTime >= CHATTER_GRACE_MS) {
                // No re-press for the full grace window -- gesture is really over.
                unsigned long heldMs = releaseTime - touchStart;
                Serial.printf("[touch] gesture ended, held %lu ms\n", heldMs);

                if (heldMs >= LONG_PRESS_MS) {
                    toggleMode();
                } else if (appMode == MODE_CAMERA) {
                    bool cooldownOver = (millis() - lastCaptureTime) > CAPTURE_COOLDOWN_MS;
                    if (cooldownOver) {
                        lastCaptureTime = millis();
                        captureRequested = true;
                    }
                }
                touchState = TOUCH_IDLE;
            }
            break;
    }
}

// ---------------------------------------------------------------------
// Resume numbering from the highest existing "imageN.jpg" on SD.
// ---------------------------------------------------------------------
void initImageCounter() {
  File root = SD.open("/");
  if (!root) {
    Serial.println("Could not open SD root to scan for existing images");
    imageCount = 1;
    return;
  }

  int maxNum = 0;
  File entry = root.openNextFile();
  while (entry) {
    if (!entry.isDirectory()) {
      String name = String(entry.name());
      int startIdx = name.indexOf("image");
      if (startIdx < 0) startIdx = name.indexOf("IMAGE");
      if (startIdx >= 0) {
        int numStart = startIdx + 5;
        int numEnd = name.indexOf('.', numStart);
        if (numEnd > numStart) {
          int num = name.substring(numStart, numEnd).toInt();
          if (num > maxNum) maxNum = num;
        }
      }
    }
    entry = root.openNextFile();
  }
  root.close();

  imageCount = maxNum + 1;
  Serial.printf("Resuming image counter at %d\n", imageCount);
}

// ---------------------------------------------------------------------
// Builds the next photo filename.
// ---------------------------------------------------------------------
String makeFilename() {
  char buf[48];
  if (timeSynced) {
    time_t now;
    time(&now);
    struct tm timeinfo;
    gmtime_r(&now, &timeinfo);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &timeinfo);
    snprintf(buf, sizeof(buf), "/img_%s_%03d.jpg", stamp, imageCount % 1000);
  } else {
    snprintf(buf, sizeof(buf), "/image%d.jpg", imageCount);
  }
  return String(buf);
}

// ---------------------------------------------------------------------
// Web UI: file grid with checkboxes + delete, plus phone time-sync JS.
// Frontend-only styling change: background #660000 (matches the panel's
// crimson), all text in COLOR #A45A5B, font-family back to the original
// plain sans-serif stack. Buttons (delete/download) and the sync-status
// line keep their own distinct colours so they're still readable/
// functional at a glance -- say the word if you want those flattened to
// the same rose colour too.
// ---------------------------------------------------------------------
void handleRoot() {
  String html = F(
    "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width, initial-scale=1'>"
    "<title>Round Cam</title><style>"
    "body{font-family:sans-serif;background:#660000;color:#A45A5B;margin:0;padding:16px;}"
    "h1{font-size:20px;margin:0 0 6px 0;color:#A45A5B;}"
    "#status{margin:4px 0 12px 0;font-size:13px;color:#8f8;}"
    "#toolbar{margin-bottom:14px;}"
    "#toolbar button{background:#c33;color:#fff;border:none;padding:8px 14px;border-radius:6px;font-size:13px;}"
    ".grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(120px,1fr));gap:10px;}"
    ".card{background:#3a1414;border-radius:8px;overflow:hidden;text-align:center;padding:6px;position:relative;}"
    ".card img{width:100%;border-radius:4px;display:block;}"
    ".card div{font-size:11px;word-break:break-all;margin:4px 0;color:#A45A5B;}"
    ".card input[type=checkbox]{position:absolute;top:8px;left:8px;width:18px;height:18px;}"
    ".del{color:#f66;font-size:16px;cursor:pointer;background:none;border:none;}"
    "a{color:#4ea1ff;text-decoration:none;font-size:12px;}"
    "</style></head><body>"
    "<h1>XIAO Round Camera</h1><div id='status'>Syncing time from this phone...</div>"
    "<div id='toolbar'><button onclick='deleteSelected()'>Delete Selected</button></div>"
    "<div class='grid'>"
  );

  File root = SD.open("/");
  if (root) {
    File entry = root.openNextFile();
    while (entry) {
      if (!entry.isDirectory()) {
        String name = String(entry.name());
        if (name.startsWith("/")) name = name.substring(1);
        String lower = name; lower.toLowerCase();
        if (lower.endsWith(".jpg") || lower.endsWith(".jpeg")) {
          html += "<div class='card'>";
          html += "<input type='checkbox' class='pick' value='" + name + "'>";
          html += "<a href='/download?file=" + name + "'>";
          html += "<img src='/view?file=" + name + "' loading='lazy'></a>";
          html += "<div>" + name + "</div>";
          html += "<a href='/download?file=" + name + "'>Download</a> ";
          html += "<button class='del' onclick=\"deleteOne('" + name + "')\">&#128465;</button>";
          html += "</div>";
        }
      }
      entry = root.openNextFile();
    }
    root.close();
  }

  html += F(
    "</div>"
    "<script>"
    "fetch('/settime?epoch=' + (Math.floor(Date.now()/1000) - new Date().getTimezoneOffset()*60))"
    ".then(()=>{document.getElementById('status').innerText='Time synced from phone.';})"
    ".catch(()=>{document.getElementById('status').innerText='Time sync failed.';});"
    "function deleteOne(name){"
    "  if(!confirm('Delete '+name+'?')) return;"
    "  fetch('/delete?files='+encodeURIComponent(name)).then(()=>location.reload());"
    "}"
    "function deleteSelected(){"
    "  var boxes=document.querySelectorAll('.pick:checked');"
    "  if(boxes.length===0){alert('No photos selected');return;}"
    "  var names=[];"
    "  boxes.forEach(function(b){names.push(b.value);});"
    "  if(!confirm('Delete '+names.length+' photo(s)?')) return;"
    "  fetch('/delete?files='+encodeURIComponent(names.join(','))).then(()=>location.reload());"
    "}"
    "</script></body></html>"
  );

  server.send(200, "text/html", html);
}

void handleSetTime() {
  if (!server.hasArg("epoch")) {
    server.send(400, "text/plain", "Missing epoch parameter");
    return;
  }
  long epoch = server.arg("epoch").toInt();
  struct timeval tv;
  tv.tv_sec = epoch;
  tv.tv_usec = 0;
  settimeofday(&tv, NULL);
  timeSynced = true;
  Serial.printf("Time synced from phone (epoch=%ld)\n", epoch);
  server.send(200, "text/plain", "OK");
}

void handleView() {
  if (!server.hasArg("file")) { server.send(400, "text/plain", "Missing file"); return; }
  String filename = "/" + server.arg("file");
  if (!SD.exists(filename)) { server.send(404, "text/plain", "Not found"); return; }
  File file = SD.open(filename, FILE_READ);
  if (!file) { server.send(500, "text/plain", "Could not open file"); return; }
  server.streamFile(file, "image/jpeg");
  file.close();
}

void handleDownload() {
  if (!server.hasArg("file")) { server.send(400, "text/plain", "Missing file"); return; }
  String filename = "/" + server.arg("file");
  if (!SD.exists(filename)) { server.send(404, "text/plain", "Not found"); return; }
  File file = SD.open(filename, FILE_READ);
  if (!file) { server.send(500, "text/plain", "Could not open file"); return; }
  server.sendHeader("Content-Disposition", "attachment; filename=" + server.arg("file"));
  server.streamFile(file, "image/jpeg");
  file.close();
}

// Deletes one or more comma-separated filenames, e.g. /delete?files=a.jpg,b.jpg
void handleDelete() {
  if (!server.hasArg("files")) { server.send(400, "text/plain", "Missing files"); return; }
  String list = server.arg("files");
  int deleted = 0, failed = 0;
  int start = 0;
  while (start < (int)list.length()) {
    int comma = list.indexOf(',', start);
    String name = (comma == -1) ? list.substring(start) : list.substring(start, comma);
    name.trim();
    if (name.length() > 0) {
      String path = "/" + name;
      if (SD.exists(path) && SD.remove(path)) {
        deleted++;
      } else {
        failed++;
        Serial.printf("Failed to delete: %s\n", path.c_str());
      }
    }
    if (comma == -1) break;
    start = comma + 1;
  }
  String resp = "Deleted " + String(deleted) + ", failed " + String(failed);
  server.send(200, "text/plain", resp);
}

// ---------------------------------------------------------------------
// Captive portal: redirect (not serve directly) so the OS actually pops
// its "Sign in to network" mini-browser instead of silently ignoring us.
// ---------------------------------------------------------------------
void sendCaptiveRedirect() {
  server.sendHeader("Location", "http://" + apIP.toString() + "/", true);
  server.send(302, "text/plain", "");
}

void handleNotFound() {
  sendCaptiveRedirect();
}

// ---------------------------------------------------------------------
// Boot IP screen -- rotated 90 degrees clockwise (unchanged rotation
// mechanism). FRONTEND CHANGE: now shows only the IP address as the
// big headline (built-in font, size 2, COLOR_DBC57F) and "Wifi
// password: capture1234" as the small subtext (size 1, COLOR_DBC57F).
// The old "Connect WiFi:" / SSID / fallback-URL lines were removed to
// match the requested two-line layout -- the SSID isn't shown on
// screen anywhere now, only here in case you want it added back.
// ---------------------------------------------------------------------
void showWiFiInfoOnScreen(IPAddress ip) {
  beginRotatedScreen(); // temporarily rotate 90° for this screen only

  tft.fillScreen(COLOR_DARK_CRIMSON);
  int cx = camera_width / 2;
  int cy = camera_height / 2;

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(COLOR_DBC57F, COLOR_DARK_CRIMSON);
  tft.setTextSize(2);
  tft.drawString(ip.toString(), cx, cy - 12);

  tft.setTextSize(1);
  tft.drawString(String("Wifi password: ") + AP_PASSWORD, cx, cy + 26);

  endRotatedScreen(); // back to normal before the live feed resumes

  servicedDelay(3000);
}

void startWiFiServer() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  apIP = WiFi.softAPIP();
  WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0)); // explicit gateway=self

  dnsServer.start(DNS_PORT, "*", apIP); // redirect all DNS lookups to us

  Serial.println("---------------------------------------------");
  Serial.printf("WiFi AP started: %s\n", AP_SSID);
  Serial.print("Gallery URL (if auto-open doesn't trigger): http://");
  Serial.println(apIP);
  Serial.println("If the popup never appears: on your phone, FORGET this");
  Serial.println("WiFi network first, then rejoin -- phones cache 'no login");
  Serial.println("needed' per SSID and won't re-check just from a code change.");
  Serial.println("---------------------------------------------");

  server.on("/", HTTP_GET, handleRoot);
  server.on("/settime", HTTP_GET, handleSetTime);
  server.on("/view", HTTP_GET, handleView);
  server.on("/download", HTTP_GET, handleDownload);
  server.on("/delete", HTTP_GET, handleDelete);

  server.on("/generate_204", sendCaptiveRedirect);          // Android
  server.on("/gen_204", sendCaptiveRedirect);                // Android (older)
  server.on("/hotspot-detect.html", sendCaptiveRedirect);    // Apple
  server.on("/library/test/success.html", sendCaptiveRedirect); // Apple (older)
  server.on("/ncsi.txt", sendCaptiveRedirect);               // Windows
  server.on("/connecttest.txt", sendCaptiveRedirect);        // Windows

  server.onNotFound(handleNotFound);
  server.begin();
}

// ---------------------------------------------------------------------
// Sensor image quality tuning. stillMode selects a few settings that
// differ between the fast 240x240 preview and a full-res JPEG still:
//   - vflip/hmirror: fixes the upside-down still photos (item 3) without
//     touching the preview path at all.
//   - ae_level/gainceiling: gives stills a brighter exposure bias and
//     more low-light headroom than the preview, since UXGA mode runs
//     slower and needs more settle time / gain to look right (item 4).
// ---------------------------------------------------------------------
void tuneCameraImageQuality(bool stillMode) {
  sensor_t * s = esp_camera_sensor_get();
  if (s == NULL) {
    Serial.println("Could not get sensor handle for tuning");
    return;
  }
  if (s->set_brightness) s->set_brightness(s, 0);
  if (s->set_contrast)   s->set_contrast(s, 1);
  if (s->set_saturation) s->set_saturation(s, 2);
  if (s->set_sharpness)  s->set_sharpness(s, 2);
  if (s->set_denoise)    s->set_denoise(s, 2);
  if (s->set_special_effect) s->set_special_effect(s, 0);
  if (s->set_whitebal)   s->set_whitebal(s, 1);
  if (s->set_awb_gain)   s->set_awb_gain(s, 1);
  if (s->set_wb_mode)    s->set_wb_mode(s, 0);
  if (s->set_exposure_ctrl) s->set_exposure_ctrl(s, 1);
  if (s->set_aec2)          s->set_aec2(s, 1);
  if (s->set_gain_ctrl)   s->set_gain_ctrl(s, 1);
  if (s->set_bpc)     s->set_bpc(s, 1);
  if (s->set_wpc)     s->set_wpc(s, 1);
  if (s->set_raw_gma) s->set_raw_gma(s, 1);
  if (s->set_lenc)    s->set_lenc(s, 1);
  if (s->set_dcw)     s->set_dcw(s, 1);

  // -- Still vs. preview differences --
  if (s->set_ae_level)    s->set_ae_level(s, stillMode ? 1 : 0);           // stills biased brighter
  if (s->set_gainceiling) s->set_gainceiling(s, stillMode ? (gainceiling_t)6 : (gainceiling_t)4); // more low-light gain for stills
  if (s->set_vflip)   s->set_vflip(s, stillMode ? STILL_VFLIP : false);    // fixes upside-down stills, preview untouched
  if (s->set_hmirror) s->set_hmirror(s, stillMode ? STILL_HMIRROR : false);
}

bool initCamera(bool stillMode) {
  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sscb_sda = SIOD_GPIO_NUM;
  config.pin_sscb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 16000000;
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.fb_count = 2;
  config.grab_mode = CAMERA_GRAB_LATEST;

  if (stillMode) {
    config.frame_size = STILL_FRAMESIZE;
    config.pixel_format = PIXFORMAT_JPEG;
    config.jpeg_quality = STILL_JPEG_QUALITY;
  } else {
    config.frame_size = FRAMESIZE_240X240;
    config.pixel_format = PIXFORMAT_RGB565;
    config.jpeg_quality = 12;
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed (%s mode), error 0x%x\n", stillMode ? "still" : "preview", err);
    return false;
  }

  tuneCameraImageQuality(stillMode);
  return true;
}

bool captureHighResPhoto(const char* filename) {
  captureInProgress = true; // battery sampling paused for the duration of this call

  esp_camera_deinit();
  delay(50);

  if (!initCamera(true)) {
    initCamera(false);
    captureInProgress = false;
    return false;
  }

  // Force auto white balance to reset and reconverge fresh, instead of
  // trusting whatever gain state it was left in from the fast 240x240
  // preview -- this stale-AWB-state-after-a-mode-switch is what was
  // causing the slight green colour cast on stills (a well-known quirk
  // on this class of camera sensor, not a hardware fault).
  sensor_t * awbSensor = esp_camera_sensor_get();
  if (awbSensor) {
    if (awbSensor->set_whitebal)  { awbSensor->set_whitebal(awbSensor, 0);  awbSensor->set_whitebal(awbSensor, 1); }
    if (awbSensor->set_awb_gain)  { awbSensor->set_awb_gain(awbSensor, 0);  awbSensor->set_awb_gain(awbSensor, 1); }
  }

  // Let AEC/AGC (exposure) AND AWB (colour) actually converge on the
  // new resolution/frame-rate before keeping a frame -- this is why
  // stills were coming out dark, and part of why they had a colour
  // cast (see item 4 notes at the top of the file).
  for (int i = 0; i < 20; i++) {
    camera_fb_t * warm = esp_camera_fb_get();
    if (warm) esp_camera_fb_return(warm);
    delay(120);
  }

  camera_fb_t * fb = esp_camera_fb_get();
  bool ok = false;
  if (fb && fb->len > 0) {
    writeFile(SD, filename, fb->buf, fb->len);
    ok = true;
  } else {
    Serial.println("High-res capture failed (no frame)");
  }
  if (fb) esp_camera_fb_return(fb);

  esp_camera_deinit();
  delay(50);
  initCamera(false);

  captureInProgress = false; // battery sampling resumes
  return ok;
}

// Waits ms milliseconds but keeps DNS/HTTP alive, so captive-portal
// probes and gallery page loads don't stall while a feedback screen shows.
void servicedDelay(unsigned long ms) {
  unsigned long start = millis();
  do {
    dnsServer.processNextRequest();
    server.handleClient();
    delay(10);
  } while (millis() - start < ms);
}

// ---------------------------------------------------------------------
// Capture-feedback screen. FRONTEND CHANGE: "PHOTO SAVED" / filename /
// "CAPTURE FAILED" now coloured COLOR_DBC57F (built-in font, unchanged
// sizes). The roundel behind the checkmark -- the part that used to be
// TFT_DARKGREEN fill / TFT_GREEN ring -- is now COLOR_A45A5B for both
// the fill and the ring. The white checkmark strokes and the red
// "failed" roundel are untouched.
// ---------------------------------------------------------------------
void showCaptureFeedback(const char* filename, bool success) {
  beginRotatedScreen();

  tft.fillScreen(TFT_WHITE);
  servicedDelay(70);
  tft.fillScreen(COLOR_DARK_CRIMSON);

  int cx = camera_width / 2;
  int cy = camera_height / 2 - 20;

  if (success) {
    tft.fillCircle(cx, cy, 34, COLOR_A45A5B);
    tft.drawCircle(cx, cy, 34, COLOR_A45A5B);
    tft.drawCircle(cx, cy, 33, COLOR_A45A5B);

    tft.drawLine(cx - 16, cy,      cx - 5,  cy + 12, TFT_WHITE);
    tft.drawLine(cx - 16, cy + 1,  cx - 5,  cy + 13, TFT_WHITE);
    tft.drawLine(cx - 5,  cy + 12, cx + 18, cy - 14, TFT_WHITE);
    tft.drawLine(cx - 5,  cy + 13, cx + 18, cy - 13, TFT_WHITE);

    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(COLOR_DBC57F, COLOR_DARK_CRIMSON);
    tft.setTextSize(2);
    tft.drawString("PHOTO SAVED", cx, cy + 55);

    tft.setTextSize(1);
    tft.drawString(filename, cx, cy + 78);
  } else {
    tft.fillCircle(cx, cy, 34, TFT_MAROON);
    tft.drawCircle(cx, cy, 34, TFT_RED);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(COLOR_DBC57F, COLOR_DARK_CRIMSON);
    tft.setTextSize(2);
    tft.drawString("CAPTURE FAILED", cx, cy + 55);
  }

  endRotatedScreen(); // back to normal before the live feed resumes

  servicedDelay(700);
}

void setup() {
  Serial.begin(115200);

  pinMode(TOUCH_INT, INPUT);
  analogReadResolution(12);

  camera_sign = initCamera(false);
  if (camera_sign) {
    Serial.println("Camera ready");
  }

  cameraFlipBuffer = (uint16_t*)heap_caps_malloc(
      (size_t)camera_width * camera_height * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
  if (cameraFlipBuffer == nullptr) {
    Serial.println("WARNING: could not allocate camera orientation buffer -- preview will show unrotated");
  }

  tft.init();
  tft.setRotation(0); // Seeed's own tested default for this panel -- camera
                      // orientation is corrected in software instead (see
                      // flipCameraFrame()), and the two UI screens that
                      // needed rotating use sprite pushRotated() instead of
                      // touching this -- so text position stays predictable
                      // and the live feed is never affected.
  tft.setPivot(camera_width / 2, camera_height / 2); // shared centre pivot
                                                       // for all pushRotated() calls

  // Boot splash -- shown once, then we fall through to SD/WiFi setup and
  // the IP screen exactly as before.
  tft.setSwapBytes(true); // matches the byte order the splash array was generated in
  tft.pushImage(0, 0, SPLASH_W, SPLASH_H, splash_image);
  tft.setSwapBytes(false); // restore default before anything else touches the panel
  delay(2500);

  tft.fillScreen(TFT_WHITE);

  if(!SD.begin(SD_CS_PIN)){
    Serial.println("Card Mount Failed");
    return;
  }
  uint8_t cardType = SD.cardType();

  if(cardType == CARD_NONE){
    Serial.println("No SD card attached");
    return;
  }

  Serial.print("SD Card Type: ");
  if(cardType == CARD_MMC){
    Serial.println("MMC");
  } else if(cardType == CARD_SD){
    Serial.println("SDSC");
  } else if(cardType == CARD_SDHC){
    Serial.println("SDHC");
  } else {
    Serial.println("UNKNOWN");
  }

  sd_sign = true;
  initImageCounter();

  startWiFiServer();

  // ---------------------------------------------------------------------
  // CALIBRATION MODE. Runs AFTER camera+WiFi/webserver are already up,
  // so the mV readings reflect real operating load (not idle). Cycles a
  // frame grab each second to simulate the live-preview draw the camera
  // does in normal use, and keeps DNS/HTTP serviced so the AP stays
  // responsive while you watch the Serial Monitor. This block only
  // exists when CALIBRATE_BATTERY is true -- flip it, flash, log your
  // full-charge and near-empty mV values, flip it back to false, plug
  // those two numbers into BATTERY_DEFICIT_VOL/BATTERY_FULL_VOL near the
  // top of the file, and reflash. This is a one-time-per-battery step.
  // ---------------------------------------------------------------------
#if CALIBRATE_BATTERY
  Serial.println("=== BATTERY CALIBRATION MODE (camera+WiFi active) ===");
  Serial.println("Log the mV value at full charge and again near your");
  Serial.println("desired empty cutoff, then set CALIBRATE_BATTERY false.");

  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(1);
  tft.drawString("CALIBRATING", camera_width / 2, camera_height / 2 - 20);

  while (true) {
    camera_fb_t *fb = esp_camera_fb_get(); // simulate normal preview draw
    if (fb) esp_camera_fb_return(fb);
    dnsServer.processNextRequest();
    server.handleClient();

    int32_t mv = battery_raw_mv();
    Serial.printf("raw D0 = %ld mV\n", (long)mv);

    // Overwrite just the number each cycle -- avoids a full-screen
    // redraw every second, which would just be wasted current draw
    // during a session that's already several minutes to hours long.
    char buf[24];
    snprintf(buf, sizeof(buf), "%ld mV   ", (long)mv);
    tft.drawString(buf, camera_width / 2, camera_height / 2 + 10);

    delay(1000);
  }
#endif

  showWiFiInfoOnScreen(apIP);

  batteryPercentSmoothed = (float)battery_level_percent();
  batteryPercent = (int32_t)batteryPercentSmoothed;
}

void loop() {
  // These need to keep running in BOTH modes -- WiFi/time-sync/gallery
  // access and the battery watchdog don't stop just because the clock
  // is on screen.
  dnsServer.processNextRequest();
  server.handleClient();
  updateBattery();
  handleTouchAndMode(); // classifies tap vs long-press, may flip appMode

  if (appMode == MODE_CLOCK) {
    draw_clock_time(); // paces itself to once per second internally
    return;
  }

  if( sd_sign && camera_sign){

    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) {
      Serial.println("Failed to get camera frame buffer");
      delay(50);
      return;
    }

    if (captureRequested) {
      captureRequested = false;
      Serial.println("display is touched");

      esp_camera_fb_return(fb);

      String filename = makeFilename();

      bool ok = captureHighResPhoto(filename.c_str());
      Serial.printf(ok ? "Saved picture: %s\n" : "Failed to save: %s\n", filename.c_str());

      String shortName = filename.startsWith("/") ? filename.substring(1) : filename;
      showCaptureFeedback(shortName.c_str(), ok);

      if (ok) imageCount++;

      fb = esp_camera_fb_get();
      if (!fb) return;
    }

    // Live preview -- unchanged: only flipCameraFrame() touches this.
    uint8_t* buf = fb->buf;
    uint32_t len = fb->len;
    flipCameraFrame((uint16_t*)buf, camera_width, camera_height);
    tft.startWrite();
    tft.setAddrWindow(0, 0, camera_width, camera_height);
    tft.pushColors(buf, len);
    tft.endWrite();

    drawBatteryOverlay(); // drawn every frame, or the camera feed erases it

    esp_camera_fb_return(fb);

    delay(10);
  }
}
