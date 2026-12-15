# esp32s3RadioMp3

Web radio + MP3 player + weather station on **ESP32-S3**, with 2.0" TFT display,
environment sensor, battery monitoring and dual I2S mono amplifiers in stereo setup.

![Assembled device, front](docs/outside.jpg)
![Assembled device, inside](docs/inside.jpg)

## Features

- **Web radio**: 21 preset streaming stations (MP3/AAC/FLAC/SOMA etc.)
- **MP3 player**: recursive scan of the microSD card (root + subfolders, up to 200 tracks,
  alphabetical), folder navigation, fast-forward, progress bar with elapsed/total time
- **Weather forecast**: OpenWeatherMap, current day + next 3 days with vector icons
  (long-press PREV from radio mode)
- **Clock**: NTP time, temperature/humidity from BME280, battery gauge
- **Offline friendly**: if no WiFi is found within 15 s at boot, it starts the SD player
  directly and retries the connection in the background
- Dual-core design (see below): audio streaming and UI run on separate cores

## Dual-core architecture

The firmware takes advantage of **both ESP32-S3 cores**:

- **Core 1** is dedicated to **audio streaming**: it runs `audio.loop()` continuously plus
  a small request queue, so playback never stutters even while the UI is busy.
- **Core 0** handles everything else: **graphics** (TFT redraw), **buttons** (with
  short/long-press detection), **I/O and sensors** (BME280, battery monitor, SD scan),
  display refresh, WiFi background reconnection and the weather download task.

The two cores communicate through volatile request flags (`reqChangeStation`,
`reqPlayTrack`, `reqSwitchToSD`, …): the UI core only *requests* an action, the audio
core *executes* it, keeping decoding timing rock-solid.

## Hardware

| Part | Notes |
|------|-------|
| ESP32-S3 DevKit (16 MB flash, 8 MB PSRAM) | main board |
| 2.0" TFT ST7789 280×240 (SPI) | shared SPI bus with the SD card |
| BME280 (I2C) | temperature / humidity |
| microSD card | MP3 library |
| 2× MAX98357A I2S mono amplifiers | left + right channel |
| 4 push buttons (to GND, `INPUT_PULLUP`) | VOL+, VOL−, NEXT, PREV |
| Battery 6.0–8.4 V via 100k/47k divider | monitored on an analog pin |

### Pinout

| Function | Pin |
|----------|-----|
| I2S | BCLK 13, LRC 14, DOUT 12 |
| Buttons | VOL+ 9, VOL− 10, NEXT 11, PREV 3 |
| SD (SPI) | MOSI 15, MISO 16, SCK 17, CS 18 |
| TFT ST7789 (shared SPI) | CS 38, DC 39, RST 40 (MOSI 15, SCK 17) |
| Battery | GPIO 4 (100k/47k divider, 6.0–8.4 V) |
| I2C (BME280 only) | SDA 8, SCL 7 |

> ⚠️ **Known PCB issue**: due to a footprint mirroring mistake in this board revision,
> the two **MAX98357A modules must be mounted upside-down (flipped over)** compared to the
> silkscreen. Check the `inside.jpg` photo for the correct orientation: the modules sit
> upside-down relative to their printed outline, otherwise there is no audio output.

Gerber files for PCB manufacturing are in [`hardware/ESP32-S3webMeteoRadio.zip`](hardware/ESP32-S3webMeteoRadio.zip).

## Firmware

### Requirements

- Arduino IDE or `arduino-cli` with **esp32 core 3.3.x**
- Libraries: [ESP32-audioI2S](https://github.com/schreibfaul1/ESP32-audioI2S) 4.0.0,
  Adafruit GFX, Adafruit ST7789, Adafruit BME280, ArduinoJson (HTTPClient is bundled
  with the ESP32 core)

### Configuration

Before compiling, edit the top of `esp32s3RadioMp3.ino`:

```cpp
#define OW_API_KEY  "YOUR_OPENWEATHERMAP_API_KEY"   // https://openweathermap.org/api
#define OW_LAT      "43.03"                          // your latitude
#define OW_LON      "10.60"                          // your longitude
#define OW_CITY     "Your City"

// ...

wifiMulti.addAP("YOUR_WIFI_SSID_1", "YOUR_WIFI_PASSWORD_1");
wifiMulti.addAP("YOUR_WIFI_SSID_2", "YOUR_WIFI_PASSWORD_2");
```

Up to two (or more) networks can be listed; the first one available is used.

### Build & upload

```bash
FQBN="esp32:esp32:esp32s3:UploadSpeed=921600,USBMode=hwcdc,CDCOnBoot=cdc,MSCOnBoot=default,DFUOnBoot=default,UploadMode=default,CPUFreq=240,FlashMode=qio,FlashSize=4M,PartitionScheme=huge_app,DebugLevel=none,PSRAM=opi,LoopCore=1,EventsCore=1,EraseFlash=none,JTAGAdapter=default,ZigbeeMode=default"
arduino-cli compile --fqbn "$FQBN" .
arduino-cli upload -p /dev/ttyACM0 --fqbn "$FQBN" .
```

Boot log is on serial @ 115200 (SSID, IP address, SD scan, current track/station).

## Usage

| Button | Radio mode | SD mode | Weather screen |
|--------|-----------|---------|----------------|
| NEXT short | next station | next track | ignored |
| NEXT long (≥1 s) | switch to SD | switch to radio | ignored |
| PREV short | previous station | previous track | next day |
| PREV long (≥1 s) | **open weather** | next folder | close weather |
| VOL+ short | volume + | volume + | ignored |
| VOL+ long | — | fast-forward +5 s | ignored |
| VOL− short | volume − | volume − | ignored |
| VOL− long | — | previous folder | ignored |

To open the weather screen from SD mode: NEXT long (back to radio), then PREV long.

### microSD layout

- FAT32 card, `.mp3` files in the root and/or in subfolders (max depth 4, max 200 files,
  sorted alphabetically). The title bar shows `folder/file`.
- Files ≤ 1 KB or unreadable are skipped at boot; a track that fails to start is
  skipped automatically after a few seconds.
- While a track is loading the display is intentionally frozen: the TFT and the SD
  share the SPI bus and redrawing would starve the audio buffering.

### Serial remote (debug)

Over USB serial @ 115200: `n` next, `p` previous, `m` radio/SD toggle,
`f`/`b` next/previous folder, `w` weather toggle.

## Repository contents

```
esp32s3RadioMp3/
├── esp32s3RadioMp3.ino          # the firmware (this is the final, working sketch)
├── README.md
├── hardware/
│   └── ESP32-S3webMeteoRadio.zip  # Gerbers for PCB manufacturing
└── docs/
    ├── inside.jpg                 # assembled board (note reversed MAX98357A!)
    └── outside.jpg                # enclosure with TFT window
```
