/*
 * Remote_Transmitter.ino
 * Freenove ESP32-S3 WROOM -- ESP-NOW remote for the LED Chaser
 *
 * Controls:
 *   BTN_PLAY (GPIO4 -> GND):
 *       Quick press  = play chaser + track once
 *       Long press   = toggle loop mode (replays with 10 s gap)
 *   BTN_MODE (GPIO5 -> GND):
 *       Toggles what the pot controls: SPEED <-> BRIGHTNESS
 *   POT (10k, wiper -> GPIO6, ends -> 3V3 and GND):
 *       SPEED mode:      chase step delay 10..100 ms (CCW = slow, CW = fast)
 *       BRIGHTNESS mode: LED brightness 10..255
 *
 * Onboard WS2812 (GPIO48) shows the current pot mode:
 *   BLUE   = speed mode
 *   AMBER  = brightness mode
 *   Brief GREEN flash = packet delivered, RED flash = delivery failed
 *
 * SETUP: Flash the receiver first. It prints its MAC address over Serial
 * at boot. Paste that MAC into receiverMac[] below, then flash this.
 *
 * Board settings (Arduino IDE): ESP32S3 Dev Module, OPI PSRAM,
 * 8MB flash, Huge APP partition (same as your other S3 sketches).
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <FastLED.h>

// ======== PASTE YOUR RECEIVER'S MAC HERE (printed at receiver boot) ========
// You MUST change this. Flash Chaser_Receiver first, open the Serial Monitor
// at 115200, and copy the MAC it prints. Example: if it prints
//   RECEIVER MAC ADDRESS: AA:BB:CC:DD:EE:FF
// this line becomes:
//   uint8_t receiverMac[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
// The remote won't run while this is still all zeros.
uint8_t receiverMac[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
// ===========================================================================

#define PIN_BTN_PLAY   4
#define PIN_BTN_MODE   5
#define PIN_POT        6     // ADC1_CH5
#define PIN_STATUS_LED 48    // onboard WS2812 on Freenove S3 WROOM

#define LONG_PRESS_MS  600
#define DEBOUNCE_MS    35
#define SEND_INTERVAL  100   // min ms between pot-change packets

// Pot ranges
#define SPEED_MIN_MS   10    // fastest chase step
#define SPEED_MAX_MS   100   // slowest chase step
#define BRIGHT_MIN     10
#define BRIGHT_MAX     255

enum Cmd : uint8_t {
  CMD_NONE      = 0,  // settings update only
  CMD_PLAY_ONCE = 1,
  CMD_LOOP_ON   = 2,
  CMD_LOOP_OFF  = 3
};

// Must match the struct in Chaser_Receiver.ino exactly
typedef struct __attribute__((packed)) {
  uint8_t cmd;
  uint8_t stepDelay;   // chase step delay in ms (10..100)
  uint8_t brightness;  // 10..255
} RemotePacket;

CRGB statusLed[1];

bool potControlsBrightness = false;  // false = speed, true = brightness
bool loopMode = false;
uint8_t curStepDelay  = 40;          // mirrors receiver defaults
uint8_t curBrightness = 80;

// Button state tracking
struct Btn {
  uint8_t pin;
  bool stable = true;          // true = released (pullup)
  bool lastRead = true;
  uint32_t lastChange = 0;
  uint32_t pressedAt = 0;
  bool longFired = false;
};
Btn btnPlay{PIN_BTN_PLAY};
Btn btnMode{PIN_BTN_MODE};

volatile int8_t lastSendStatus = -1;  // -1 none, 0 fail, 1 ok
uint32_t flashUntil = 0;
CRGB flashColor;
uint32_t lastPotSend = 0;
int potFiltered = -1;

// ---- ESP-NOW send callback (Arduino-ESP32 core 3.x signature) ----
void onDataSent(const wifi_tx_info_t *info, esp_now_send_status_t status) {
  lastSendStatus = (status == ESP_NOW_SEND_SUCCESS) ? 1 : 0;
}
// If you're on Arduino-ESP32 core 2.x, use this signature instead:
// void onDataSent(const uint8_t *mac, esp_now_send_status_t status) { ... }

void sendPacket(uint8_t cmd) {
  RemotePacket pkt;
  pkt.cmd        = cmd;
  pkt.stepDelay  = curStepDelay;
  pkt.brightness = curBrightness;
  esp_err_t r = esp_now_send(receiverMac, (uint8_t *)&pkt, sizeof(pkt));
  if (r != ESP_OK) lastSendStatus = 0;
}

void showModeColor() {
  statusLed[0] = potControlsBrightness ? CRGB(255, 120, 0) : CRGB::Blue;
  FastLED.show();
}

void setup() {
  Serial.begin(115200);
  delay(300);

  pinMode(PIN_BTN_PLAY, INPUT_PULLUP);
  pinMode(PIN_BTN_MODE, INPUT_PULLUP);
  analogReadResolution(12);

  FastLED.addLeds<WS2812B, PIN_STATUS_LED, GRB>(statusLed, 1);
  FastLED.setBrightness(40);

  // Stop here (solid red LED) until the receiver's MAC has been pasted in
  bool macSet = false;
  for (int i = 0; i < 6; i++) if (receiverMac[i] != 0x00) macSet = true;
  if (!macSet) {
    statusLed[0] = CRGB::Red;
    FastLED.show();
    while (true) {
      Serial.println("receiverMac[] is still all zeros!");
      Serial.println("Flash Chaser_Receiver, copy the MAC it prints at boot,");
      Serial.println("paste it into receiverMac[] in this sketch, and upload again.");
      delay(3000);
    }
  }

  showModeColor();

  WiFi.mode(WIFI_STA);
  Serial.print("Transmitter MAC: ");
  Serial.println(WiFi.macAddress());

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed -- rebooting");
    delay(2000);
    ESP.restart();
  }
  esp_now_register_send_cb(onDataSent);

  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, receiverMac, 6);
  peer.channel = 0;       // current channel (both radios idle on ch 1)
  peer.encrypt = false;
  if (esp_now_add_peer(&peer) != ESP_OK) {
    Serial.println("Failed to add peer -- check receiverMac[]");
  }
  Serial.println("Remote ready.");
}

// Returns: 0 = nothing, 1 = short press, 2 = long press
uint8_t pollButton(Btn &b) {
  uint8_t event = 0;
  bool raw = digitalRead(b.pin);
  if (raw != b.lastRead) {
    b.lastRead = raw;
    b.lastChange = millis();
  }
  if (millis() - b.lastChange > DEBOUNCE_MS && raw != b.stable) {
    b.stable = raw;
    if (!raw) {                      // pressed
      b.pressedAt = millis();
      b.longFired = false;
    } else {                         // released
      if (!b.longFired && millis() - b.pressedAt < LONG_PRESS_MS) event = 1;
    }
  }
  // Fire long press while still held
  if (!b.stable && !b.longFired && millis() - b.pressedAt >= LONG_PRESS_MS) {
    b.longFired = true;
    event = 2;
  }
  return event;
}

void pollPot() {
  int raw = analogRead(PIN_POT);                       // 0..4095
  potFiltered = (potFiltered < 0) ? raw
              : (potFiltered * 3 + raw) / 4;           // light smoothing

  bool changed = false;
  if (potControlsBrightness) {
    uint8_t v = map(potFiltered, 0, 4095, BRIGHT_MIN, BRIGHT_MAX);
    if (abs((int)v - (int)curBrightness) >= 4) { curBrightness = v; changed = true; }
  } else {
    // CW (high reading) = faster = smaller delay
    uint8_t v = map(potFiltered, 0, 4095, SPEED_MAX_MS, SPEED_MIN_MS);
    if (abs((int)v - (int)curStepDelay) >= 2) { curStepDelay = v; changed = true; }
  }

  if (changed && millis() - lastPotSend >= SEND_INTERVAL) {
    lastPotSend = millis();
    sendPacket(CMD_NONE);
    Serial.printf("Pot -> stepDelay=%u ms  brightness=%u\n", curStepDelay, curBrightness);
  }
}

void loop() {
  uint8_t evPlay = pollButton(btnPlay);
  uint8_t evMode = pollButton(btnMode);

  if (evPlay == 1) {
    Serial.println("PLAY ONCE");
    sendPacket(CMD_PLAY_ONCE);
  } else if (evPlay == 2) {
    loopMode = !loopMode;
    Serial.println(loopMode ? "LOOP ON" : "LOOP OFF");
    sendPacket(loopMode ? CMD_LOOP_ON : CMD_LOOP_OFF);
  }

  if (evMode == 1 || evMode == 2) {
    potControlsBrightness = !potControlsBrightness;
    Serial.println(potControlsBrightness ? "Pot -> BRIGHTNESS" : "Pot -> SPEED");
    showModeColor();
  }

  pollPot();

  // Status LED feedback for last send result
  if (lastSendStatus >= 0) {
    flashColor = lastSendStatus ? CRGB::Green : CRGB::Red;
    flashUntil = millis() + 120;
    lastSendStatus = -1;
    statusLed[0] = flashColor;
    FastLED.show();
  }
  if (flashUntil && millis() > flashUntil) {
    flashUntil = 0;
    showModeColor();
  }

  delay(5);
}
