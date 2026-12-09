/*
 * Chaser_Receiver.ino
 * Freenove ESP32-S3 WROOM -- Knight Rider chaser + MP3, now ESP-NOW controlled
 *
 * This is your original LED_Chaser_Theme sketch with ESP-NOW added:
 *   - Prints its MAC ADDRESS over Serial at boot (paste into the
 *     transmitter's receiverMac[] array).
 *   - Waits idle at power-up; the show starts on remote command.
 *   - CMD_PLAY_ONCE  : run chaser + track one time
 *   - CMD_LOOP_ON    : run repeatedly with a 10 s pause between plays
 *   - CMD_LOOP_OFF   : finish the current play, then stop
 *   - Every packet also carries stepDelay (chase speed) and brightness,
 *     applied live.
 *
 * Hardware is unchanged: WS2812B on GPIO1 via SN74AHCT125, SD card on
 * 2/47/21/42, PCM5102A I2S on 41/40/39.
 *
 * Board settings: ESP32S3 Dev Module, OPI PSRAM, 8MB flash, Huge APP.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_mac.h>
#include <FastLED.h>
#include <SPI.h>
#include <SD.h>
#include <FS.h>
#include "Audio.h"

#define LED_PIN      1
#define NUM_LEDS     29
#define LED_TYPE     WS2812B
#define COLOR_ORDER  GRB
#define FADE_AMOUNT  64
#define FADE_FRAMES  24

// ===== KITT comet-tail mode =====
// Uncomment the line below for a Knight Rider style chase with a fading
// tail behind the lead LED. Leave commented for the original single-pixel chase.
//#define KITT_MODE
#define KITT_TAIL_FADE  180   // 1-255; higher = shorter tail, lower = longer tail

#define SD_CS        2
#define SD_MOSI      47
#define SD_MISO      21
#define SD_SCK       42

#define I2S_BCLK     41
#define I2S_LRC      40
#define I2S_DOUT     39

#define TRACK_PATH   "/track.mp3"
#define VOLUME       15        // 0-21
#define LOOP_GAP_MS  10000UL   // 10 s between plays in loop mode

CRGB leds[NUM_LEDS];
Audio audio;

enum State { IDLE, CHASING, FADING_OUT, WAIT_LOOP };
State state = IDLE;
int pos = 0;
int dir = 1;
bool stopRequested = false;
uint32_t lastStep = 0;
int fadeCounter = 0;
uint32_t loopWaitStart = 0;

// Live-adjustable settings (defaults match your original sketch)
volatile uint8_t stepDelay  = 40;
volatile uint8_t brightness = 80;

// Flags set by the ESP-NOW callback, handled in loop()
volatile bool reqPlayOnce = false;
volatile bool loopMode    = false;
volatile bool settingsDirty = true;

// Must match the struct in Remote_Transmitter.ino exactly
typedef struct __attribute__((packed)) {
  uint8_t cmd;         // 0 none, 1 play once, 2 loop on, 3 loop off
  uint8_t stepDelay;
  uint8_t brightness;
} RemotePacket;

// ---- ESP-NOW receive callback (Arduino-ESP32 core 3.x signature) ----
void onDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len != sizeof(RemotePacket)) return;
  RemotePacket pkt;
  memcpy(&pkt, data, sizeof(pkt));

  stepDelay  = constrain(pkt.stepDelay, 5, 200);
  brightness = max((int)pkt.brightness, 5);
  settingsDirty = true;

  switch (pkt.cmd) {
    case 1: reqPlayOnce = true;  break;
    case 2: loopMode = true;  reqPlayOnce = true; break;
    case 3: loopMode = false; break;
    default: break;  // settings-only packet
  }
}
// If you're on Arduino-ESP32 core 2.x, use this signature instead:
// void onDataRecv(const uint8_t *mac, const uint8_t *data, int len) { ... }

void startShow() {
  audio.stopSong();
  if (!audio.connecttoFS(SD, TRACK_PATH)) {
    Serial.println("Track not found");
  }
  pos = 0;
  dir = 1;
  stopRequested = false;
  fadeCounter = 0;
  state = CHASING;
  Serial.println("Show started");
}

void setup() {
  Serial.begin(115200);
  delay(500);

  // ---- Hardware init FIRST, matching the original sketch's proven order ----
  FastLED.addLeds<LED_TYPE, LED_PIN, COLOR_ORDER>(leds, NUM_LEDS);
  FastLED.setBrightness(brightness);
  FastLED.clear(true);

  SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  pinMode(SD_CS, OUTPUT);
  digitalWrite(SD_CS, HIGH);
  delay(50);

  bool sdOk = false;
  for (int i = 0; i < 3 && !sdOk; i++) {
    sdOk = SD.begin(SD_CS);
    if (!sdOk) {
      Serial.printf("SD mount attempt %d failed\n", i + 1);
      delay(250);
    }
  }
  if (!sdOk) {
    Serial.println("SD mount failed -- check card / wiring / 3V3 power");
    while (1) delay(1000);
  }
  Serial.println("SD mounted");

  audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
  audio.setVolume(VOLUME);

  // ---- ESP-NOW setup: MAC printed here, copy it to the transmitter ----
  // Read MAC from eFuse directly so the value is valid regardless of WiFi state.
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  Serial.println();
  Serial.println("==========================================");
  Serial.printf ("  RECEIVER MAC ADDRESS: %02X:%02X:%02X:%02X:%02X:%02X\n",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  Serial.println("  Paste this into receiverMac[] in");
  Serial.println("  Remote_Transmitter.ino");
  Serial.println("==========================================");

  WiFi.mode(WIFI_STA);
  delay(100);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed -- rebooting");
    delay(2000);
    ESP.restart();
  }
  esp_now_register_recv_cb(onDataRecv);

  Serial.println("Idle -- waiting for remote command");
}

void loop() {
  audio.loop();

  // Apply live setting changes from the remote
  if (settingsDirty) {
    settingsDirty = false;
    FastLED.setBrightness(brightness);
    if (state == CHASING) FastLED.show();   // brightness change visible immediately
  }

  // Handle play request (a press mid-play is ignored -- show is already going)
  if (reqPlayOnce) {
    if (state == IDLE || state == WAIT_LOOP) startShow();
    reqPlayOnce = false;
  }

  // Loop-mode gap timer
  if (state == WAIT_LOOP) {
    if (!loopMode) {
      state = IDLE;
      Serial.println("Loop cancelled -- idle");
    } else if (millis() - loopWaitStart >= LOOP_GAP_MS) {
      startShow();
    }
    return;
  }

  if (state == IDLE) return;
  if (millis() - lastStep < stepDelay) return;
  lastStep = millis();

  if (state == CHASING) {
#ifdef KITT_MODE
    fadeToBlackBy(leds, NUM_LEDS, KITT_TAIL_FADE);
#else
    FastLED.clear();
#endif
    leds[pos] = CRGB::Red;
    FastLED.show();

    if (!audio.isRunning()) stopRequested = true;

    pos += dir;
    if (pos >= NUM_LEDS) {
      pos = NUM_LEDS - 2;
      dir = -1;
    } else if (pos < 0) {
      pos = 1;
      dir = 1;
      if (stopRequested) {
        state = FADING_OUT;
        fadeCounter = 0;
      }
    }
  } else if (state == FADING_OUT) {
    fadeToBlackBy(leds, NUM_LEDS, FADE_AMOUNT);
    FastLED.show();
    if (++fadeCounter >= FADE_FRAMES) {
      FastLED.clear(true);
      if (loopMode) {
        state = WAIT_LOOP;
        loopWaitStart = millis();
        Serial.println("Play finished -- next run in 10 s");
      } else {
        state = IDLE;
        Serial.println("Play finished -- idle");
      }
    }
  }
}

void audio_eof_mp3(const char *info) {
  Serial.print("Track finished: ");
  Serial.println(info);
}
