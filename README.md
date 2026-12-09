# KITT Scanner Light Bar (Knight Rider Inspired)

A Knight Rider-style scanner light bar: a red light sweeps back and forth across a WS2812B LED strip while an MP3 plays from an SD card. A second board works as a **wireless ESP-NOW remote** to start the show, loop it, and change the speed and brightness live.

From the Bmonster Laboratory YouTube video **"How to Build a KITT Scanner Light Bar Knight Rider Inspired"**.

## How it works

The project uses two Freenove ESP32-S3 WROOM boards:

| Board | Sketch | Job |
|---|---|---|
| **Light bar (receiver)** | `Chaser_Receiver` | Drives the LED strip, plays `/track.mp3` from the SD card through a PCM5102A DAC, and listens for remote commands |
| **Remote (transmitter)** | `Remote_Transmitter` | Two buttons and a knob. Sends commands to the light bar over ESP-NOW (no WiFi router needed) |

At power-up the light bar sits idle and waits for the remote. When a show runs, the sweep keeps going until the track ends, finishes its pass, and fades out.

## Parts

**Light bar**
- Freenove ESP32-S3 WROOM
- WS2812B LED strip (29 LEDs in the sketch, so change `NUM_LEDS` to match yours)
- SN74AHCT125 quad buffer (3.3V to 5V level shifter for the LED data line) plus a small series resistor on the data line (300–500 Ω is typical)
- PCM5102A I2S DAC module (the purple board with a 3.5 mm jack)
- MicroSD card adapter (HW-125 style, 5V) and a microSD card
- Powered speaker, plugged into the DAC's 3.5 mm jack
- 5V power supply big enough for your LED strip

**Remote**
- Freenove ESP32-S3 WROOM
- 2 push buttons (play, mode)
- 10k potentiometer

## Wiring

All the light bar parts share the same 5V supply and ground.

### 1. LED strip through the SN74AHCT125 level shifter

![LED strip and level shifter wiring](docs/wiring-1-led-strip-level-shifter.jpg)

| SN74AHCT125 pin | Connects to |
|---|---|
| 1 (1OE) | GND (turns buffer 1 on) |
| 2 (1A) | ESP32-S3 GPIO 1 |
| 3 (1Y) | Resistor, then the LED strip data in |
| 7 (GND) | GND |
| 14 (VCC) | 5V |

LED strip: 5V, GND, and data from pin 3 through the resistor.

**Why the level shifter?** The ESP32-S3 outputs 3.3V logic (a high is only guaranteed to be about 2.64V), but a WS2812B running on 5V wants about 3.5V to reliably read a 1. The SN74AHCT125 runs on 5V and reads anything over 2V as high, so it turns the ESP32's 3.3V signal into a clean 5V one.

**Recommended (from the SN74AHCT125 datasheet):**
- **Don't leave the unused buffers floating.** Tie pins 4, 10 and 13 (the other OE pins) to 5V, and pins 5, 9 and 12 (the other inputs) to GND.
- **Add a 0.1 µF capacitor** from pin 14 to GND, close to the chip.

### 2. PCM5102A audio DAC

![PCM5102A wiring](docs/wiring-2-audio-pcm5102a.jpg)

| PCM5102A | ESP32-S3 |
|---|---|
| BCK | GPIO 41 |
| DIN | GPIO 39 |
| LCK | GPIO 40 |
| SCK | **GND** |
| GND | GND |
| VIN | 5V |

Tying **SCK to GND** is what makes the DAC generate its own clock from BCK, so only 3 signal wires are needed.

**No sound?** On the back of most of these purple boards there are 4 small solder jumpers (labeled 1–4). They set the chip's control pins and need to be: **1 (FLT) = L, 2 (DEMP) = L, 3 (XSMT) = H, 4 (FMT) = L.** If XSMT isn't set high, the DAC stays muted.

### 3. MicroSD card

![MicroSD card wiring](docs/wiring-3-sd-card.jpg)

| SD adapter | ESP32-S3 |
|---|---|
| CS | GPIO 2 |
| SCK | GPIO 42 |
| MOSI | GPIO 47 |
| MISO | GPIO 21 |
| VCC | 5V |
| GND | GND |

Format the card **FAT32** and copy your MP3 to the root of the card, named exactly **`track.mp3`**.

### 4. Remote (transmitter)

![Remote wiring](docs/wiring-4-remote-transmitter.jpg)

| Part | ESP32-S3 |
|---|---|
| Play button | GPIO 4 and GND |
| Mode button | GPIO 5 and GND |
| Potentiometer | Ends to 3V3 and GND, middle (wiper) to GPIO 6 |

The buttons use the ESP32's internal pull-ups, so no resistors are needed. The remote can run from USB.

## Software setup

1. **Arduino IDE** with the **esp32 board package by Espressif** (version 3.x).
2. Libraries (Sketch → Include Library → Manage Libraries):
   - **FastLED** (both boards)
   - **ESP32-audioI2S** by schreibfaul1 (light bar only), which provides `Audio.h`
3. Board settings for **both** boards: **ESP32S3 Dev Module**, PSRAM: **OPI PSRAM**, Flash Size: **8MB**, Partition Scheme: **Huge APP**.

## Build steps (in this order)

1. **Flash the light bar first.** Open `Chaser_Receiver/Chaser_Receiver.ino` and upload it.
2. **Get YOUR light bar's MAC address.** Open the Serial Monitor at **115200**. At boot it prints a box like this, with your board's own address:
   ```
   RECEIVER MAC ADDRESS: AA:BB:CC:DD:EE:FF
   ```
   Every ESP32 has its own MAC, so you have to read yours from your board. (`AA:BB:CC:DD:EE:FF` is just an example.)
3. **Paste it into the remote.** Open `Remote_Transmitter/Remote_Transmitter.ino` and replace the zeros in this line with your MAC, written as hex bytes:
   ```cpp
   uint8_t receiverMac[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};   // before
   uint8_t receiverMac[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};   // after (use YOUR numbers)
   ```
   **You must do this step.** The remote ships with all zeros and won't run until you put in your own light bar's MAC. Its LED stays solid red, and the Serial Monitor tells you what to do.
4. **Flash the remote.**
5. Power both boards, press **Play**, and enjoy.

## Using the remote

| Control | What it does |
|---|---|
| **Play, quick press** | Run the sweep and the track once |
| **Play, long press** (0.6 s) | Loop mode on/off. Replays with a 10 s gap. Turning it off lets the current run finish |
| **Mode button** | Switch what the knob controls: speed or brightness |
| **Knob** | Speed mode: sweep speed (clockwise = faster). Brightness mode: LED brightness |

The remote's onboard RGB LED shows what's going on:
- **Blue** = knob controls speed
- **Amber** = knob controls brightness
- **Quick green flash** = command delivered, **red flash** = delivery failed

## Settings you can change

In `Chaser_Receiver.ino`:

| Setting | Default | What it does |
|---|---|---|
| `KITT_MODE` | off | Uncomment `#define KITT_MODE` for the classic KITT comet tail that fades behind the light. Off = a single moving light |
| `KITT_TAIL_FADE` | 180 | Tail length in KITT mode. Higher = shorter tail |
| `NUM_LEDS` | 29 | Number of LEDs on your strip |
| `VOLUME` | 15 | Audio volume, 0–21 |
| `LOOP_GAP_MS` | 10000 | Pause between plays in loop mode (ms) |
| `TRACK_PATH` | `/track.mp3` | File name on the SD card |

In `Remote_Transmitter.ino`: `SPEED_MIN_MS` / `SPEED_MAX_MS` (sweep speed range), `BRIGHT_MIN` / `BRIGHT_MAX`, and `LONG_PRESS_MS`.

## Troubleshooting

- **Light bar is stuck saying "SD mount failed"**: check the SD wiring, make sure the card is FAT32, and that the adapter has 5V.
- **"Track not found"**: the file must be in the root of the card and named exactly `track.mp3`.
- **LEDs flicker or show wrong colors**: check the SN74AHCT125 wiring and its 5V power, and that the strip, the chip and the ESP32 all share ground.
- **No sound**: check the 4 solder jumpers on the back of the PCM5102A board (see above), that SCK goes to GND, and that the speaker is on and turned up.
- **Remote LED is solid red and nothing happens**: you haven't put your light bar's MAC into `receiverMac[]` yet. See step 3 of the build steps.
- **Remote flashes red when you press a button**: the MAC in `receiverMac[]` doesn't match your light bar, or the light bar isn't powered. Re-check the MAC from the light bar's Serial Monitor.
- **Compile error in `onDataSent` or `onDataRecv`**: the ESP-NOW callback format changed between esp32 board package versions. Update the board package to the latest 3.x. On older versions, use the alternate callback shown in the comments in each sketch.

## Datasheets

- PCM5102A audio DAC (Texas Instruments): https://www.ti.com/product/PCM5102A
- SN74AHCT125 buffer / level shifter (Texas Instruments): https://www.ti.com/product/SN74AHCT125

## Files

```
Chaser_Receiver/
  Chaser_Receiver.ino       light bar: LEDs, MP3 audio, ESP-NOW receiver
Remote_Transmitter/
  Remote_Transmitter.ino    wireless remote: buttons, knob, ESP-NOW sender
docs/
  wiring-*.jpg              wiring diagrams
```

Each sketch is in a folder with the same name, which the Arduino IDE needs. Don't rename them.

---

Part of the **Bmonster Laboratory** builds. If this helps you, give the repo a ⭐. Stuck? Open an Issue.
