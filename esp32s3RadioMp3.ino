#include "Audio.h"
#include "WiFi.h"
#include <WiFiMulti.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <Adafruit_BME280.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>

// ---------- WIFI ----------
#define WIFI_TIMEOUT_MS 15000UL   // tempo max attesa WiFi all'avvio, poi si va avanti in SD

// ---------- PIN I2S ----------
#define I2S_DOUT  12
#define I2S_BCLK  13
#define I2S_LRC   14

// ---------- PIN PULSANTI ----------
#define VOL_UP       9
#define VOL_DOWN     10
#define STATION_NEXT 11
#define STATION_PREV  3

// ---------- PIN SD (SPI) ----------
#define SD_MOSI  15
#define SD_MISO  16
#define SD_SCK   17
#define SD_CS    18

// ---------- PIN BATTERIA ----------
#define BAT_PIN   4
#define BAT_R1    100000.0
#define BAT_R2    47000.0
#define BAT_MAX   8.4
#define BAT_MIN   6.0
#define ADC_REF   3.3
#define ADC_RES   4095.0

// ---------- TFT ST7789 (SPI condiviso con SD) ----------
#define TFT_CS    38
#define TFT_DC    39
#define TFT_RST   40
#define TFT_WIDTH  280
#define TFT_HEIGHT 240

// ---------- I2C (solo BME280) ----------
#define SDA_PIN   8
#define SCL_PIN   7

// ---------- COLORI TFT ----------
#define COL_BG        0x0000
#define COL_WHITE     0xFFFF
#define COL_YELLOW    0xFFE0
#define COL_CYAN      0x07FF
#define COL_ORANGE    0xFD20
#define COL_GREEN     0x07E0
#define COL_RED       0xF800
#define COL_GRAY      0x8410
#define COL_DARKGRAY  0x4208
#define COL_HEADER_BG 0x0010

// ---------- TIMING ----------
#define LONG_PRESS_MS 1000

// ---------- OPENWEATHER (previsione meteo) ----------
// Get a free key at https://openweathermap.org/api and adjust lat/lon/city
#define OW_API_KEY  "YOUR_OPENWEATHERMAP_API_KEY"
#define OW_LAT      "43.03"
#define OW_LON      "10.60"
#define OW_CITY     "Venturina Terme"

// ===== OGGETTI =====
Audio             audio;
Adafruit_ST7789   tft = Adafruit_ST7789(TFT_CS, TFT_DC, TFT_RST);
Adafruit_BME280   bme;
Preferences       prefs;
SemaphoreHandle_t stateMutex;

// ===== WIFI =====
// Enter your networks here (fallback: the first available AP is used)
String ssid     = "YOUR_WIFI_SSID";
String password = "YOUR_WIFI_PASSWORD";
WiFiMulti wifiMulti;

// ===== STATO GENERALE =====
int  volume = 10;
bool modeSD = false;
bool wifiAvailable = false;   // true se connesso al WiFi
volatile unsigned long wifiRefusedAt = 0;  // timestamp ultimo tentativo radio senza WiFi

// ===== STATO PULSANTI =====
bool          lastUp        = HIGH;
bool          lastDown      = HIGH;
bool          lastPrev      = HIGH;
bool          lastNext      = HIGH;
unsigned long nextPressTime = 0;
bool          nextHandled   = false;
unsigned long prevPressTime = 0;
bool          prevHandled   = false;
unsigned long upPressTime   = 0;
bool          upLongActive  = false;
unsigned long downPressTime = 0;
bool          downLongActive = false;

// ===== DISPLAY =====
unsigned long lastDisplay = 0;
unsigned long lastScroll  = 0;
String lastTopLabel = "";
String lastTitle    = "";
int    lastVolume   = -1;
bool   forceRedraw  = true;

// ===== BME280 =====
bool  bmeAvailable = false;
float bmeTemp      = 0.0;
float bmeHum       = 0.0;
unsigned long lastBmeRead = 0;

// ===== METEO =====
struct DayWeather {
  String dayName;
  float  tempMin;
  float  tempMax;
  String description;
  String iconCode;
};
DayWeather weatherDays[4];
bool       weatherLoaded  = false;
bool       weatherLoading = false;
String     weatherError   = "";
bool       modeMeteo      = false;
int        meteoDay       = 0;

// ===== RADIO =====
String streamTitle    = "";
bool   hasTitle       = false;
int    scrollOffset   = 0;
int    currentStation = 0;

// ===== DIAGNOSI TEMPI AVVIO BRANO =====
volatile unsigned long playReqMs = 0;   // millis() dell'ultima Play andata a buon fine (0 = nessun attesa)

// ===== VU-METER (Audio 4.x: valori via evento evt_vu, 0-255) =====
volatile uint8_t vuLeft  = 0;
volatile uint8_t vuRight = 0;

const char* stations[] = {
  "http://vis.media-ice.musicradio.com/CapitalMP3",
  "http://icecast.unitedradio.it/Virgin.mp3",
  "https://kisskiss.fluidstream.eu/KissKiss.mp3",
  "https://kk.fluidstream.eu/kk_hits.mp3",
  "https://kk.fluidstream.eu/kk_soft.mp3",
  "https://kk.fluidstream.eu/kk_latina.mp3",
  "http://icecast.unitedradio.it/r101_mp3",
  "http://edge.radiomontecarlo.net/RMC.mp3",
  "http://icy.unitedradio.it/VirginRockClassics.mp3",
  "http://icy.unitedradio.it/VirginRock80.mp3",
  "http://icy.unitedradio.it/VirginRockHits.mp3",
  "http://streamingv2.shoutcast.com/radiofreccia",
  "http://mixr.100xr.com:8000/",
  "http://s2-webradio.rockantenne.de/70er-rock/stream/mp3",
  "http://live.ncradio.fm/320",
  "http://stream06.dotpoint.nl:8050/xradio.flac",
  "http://stream.radioparadise.com/mp3-192",
  "https://www.radiorel.ax/play",
  "http://89.223.45.5:8000/progressive-flac",
  "http://ice1.somafm.com/u80s-64-aac",
  "http://icecast.unitedradio.it/Radio24.mp3"
};

const char* stationNames[] = {
  "CAPITAL FM",
  "VIRGIN RADIO",
  "KISS KISS ITALIA",
  "KISS KISS HITS",
  "KISS KISS SOFT",
  "KISS KISS LATINA",
  "RADIO 101",
  "RADIO MONTECARLO",
  "VIRGIN ROCK CLASSICS",
  "VIRGIN ROCK 80",
  "VIRGIN ROCK HITS",
  "RADIO FRECCIA",
  "MILANO XR",
  "ROCK ANTENNE 70s",
  "NEW CLEAR RADIO",
  "XRADIO",
  "RADIO PARADISE",
  "RADIO RELAX",
  "PROGRESSIVE FLAC",
  "SOMAFM UNDERGROUND 80s",
  "RADIO 24"
};

int stationCount = sizeof(stations) / sizeof(stations[0]);

// ===== SD =====
bool   sdAvailable      = false;
int    totalTracks      = 0;
int    currentTrack     = 0;
String tracks[200];
String currentTrackName = "";
bool   trackFinished    = false;

// ===== FLAG RICHIESTE Core 0 -> Core 1 =====
volatile bool reqChangeStation = false;
volatile int  reqStationIndex  = 0;
volatile bool reqSwitchToSD    = false;
volatile bool reqSwitchToRadio = false;
volatile bool reqPlayTrack     = false;
volatile int  reqTrackIndex    = 0;

// ============================================================
// BATTERIA
// ============================================================
int getBatteryPercent() {
  long sum = 0;
  for(int i = 0; i < 16; i++) {
    sum += analogRead(BAT_PIN);
    delay(2);
  }
  float raw  = sum / 16.0;
  float vPin = (raw / ADC_RES) * ADC_REF;
  float vBat = vPin * (BAT_R1 + BAT_R2) / BAT_R2;
  return constrain((int)((vBat - BAT_MIN) / (BAT_MAX - BAT_MIN) * 100.0), 0, 100);
}

// ============================================================
// SCANSIONE SD (ricorsiva: include sottocartelle, max 200 MP3)
// ============================================================
// Scansione a due passi (sicura): prima file del livello, poi sottocartelle
void scanLevel(const char* path, int depth) {
  if(depth > 4 || totalTracks >= 200) return;
  File dir = SD.open(path);
  if(!dir || !dir.isDirectory()) { if(dir) dir.close(); return; }
  String subdirs[32];
  int nsub = 0;
  File f = dir.openNextFile();
  while(f && totalTracks < 200) {
    String n = String(f.name());
    String full;
    if(n.startsWith("/")) full = n;
    else {
      String base = String(path);
      if(!base.endsWith("/")) base += "/";
      full = base + n;
    }
    bool isDir = f.isDirectory();
    f.close();
    if(isDir) {
      if(nsub < 32) subdirs[nsub++] = full;
    } else {
      String nl = full;
      nl.toLowerCase();
      if(nl.endsWith(".mp3")) {
        // Scarta file vuoti o non apribili: causano stalli/silenzio all'avvio brano
        File cf = SD.open(full.c_str());
        if(cf && !cf.isDirectory() && cf.size() > 1024) {
          tracks[totalTracks++] = full;
          Serial.printf("Trovato: %s\n", full.c_str());
        } else {
          Serial.printf("Scartato: %s\n", full.c_str());
        }
        if(cf) cf.close();
      }
    }
    f = dir.openNextFile();
  }
  if(f) f.close();
  dir.close();
  for(int i = 0; i < nsub && totalTracks < 200; i++) {
    scanLevel(subdirs[i].c_str(), depth + 1);
  }
}

void sortTracks() {
  // Insertion sort: 200 elementi al boot e' trascurabile, raggruppa le cartelle
  for(int i = 1; i < totalTracks; i++) {
    String key = tracks[i];
    int j = i - 1;
    while(j >= 0 && tracks[j] > key) { tracks[j + 1] = tracks[j]; j--; }
    tracks[j + 1] = key;
  }
}

void scanSD() {
  totalTracks = 0;
  File root = SD.open("/");
  if(!root) { Serial.println("Errore apertura root SD"); return; }
  root.close();
  scanLevel("/", 0);
  sortTracks();
  Serial.printf("Totale MP3 (incluse sottocartelle): %d\n", totalTracks);
}

// ---------- Helper cartelle ----------
String folderOfPath(const String& p) {
  int s = p.lastIndexOf('/');
  if(s <= 0) return "/";
  return p.substring(0, s);
}
String fileBaseOfPath(const String& p) {
  int s = p.lastIndexOf('/');
  String b = (s >= 0) ? p.substring(s + 1) : p;
  int d = b.lastIndexOf('.');
  if(d > 0) b = b.substring(0, d);
  return b;
}
// Percorso da mostrare: cartella/file senza '/' iniziale ne' estensione
String displayOfPath(const String& p) {
  String d = p.startsWith("/") ? p.substring(1) : p;
  int dot = d.lastIndexOf('.');
  if(dot > 0) d = d.substring(0, dot);
  return d;
}

// ============================================================
// CALLBACK AUDIO
// ============================================================
void my_audio_info(Audio::msg_t m) {
  switch(m.e) {
    case Audio::evt_streamtitle: {
      String raw = String(m.msg);
      int sep1 = raw.indexOf('~');
      if(sep1 > 0) {
        String artist = raw.substring(0, sep1);
        int sep2 = raw.indexOf('~', sep1 + 1);
        String title = (sep2 > 0) ? raw.substring(sep1 + 1, sep2)
                                  : raw.substring(sep1 + 1);
        streamTitle = artist + " - " + title;
      } else {
        streamTitle = raw;
      }
      hasTitle     = true;
      scrollOffset = 0;
      Serial.printf("TITOLO: %s\n", streamTitle.c_str());
      break;
    }
    case Audio::evt_vu:
      if(m.vec1.size() >= 2) {
        vuLeft  = (uint8_t)m.vec1[0];
        vuRight = (uint8_t)m.vec1[1];
      }
      break;
    case Audio::evt_eof:
      if(modeSD) trackFinished = true;
      break;
    case Audio::evt_info:
      Serial.printf("INFO: %s\n", m.msg);
      if(playReqMs && m.msg && strstr(m.msg, "stream ready")) {
        Serial.printf("Avvio audio %lu ms dopo Play\n", millis() - playReqMs);
        playReqMs = 0;
      }
      break;
    default:
      break;
  }
}

// ============================================================
// FUNZIONI AUDIO — eseguite solo dal Core 1
// ============================================================
void doChangeStation(int newStation) {
  currentStation = newStation;
  streamTitle    = "";
  scrollOffset   = 0;
  hasTitle       = false;
  audio.connecttohost(stations[currentStation]);
  prefs.putInt("station", currentStation);
  forceRedraw = true;
  Serial.printf("Stazione: %d - %s\n", currentStation, stationNames[currentStation]);
}

void doPlayTrack(int idx) {
  if(!sdAvailable || totalTracks == 0) return;
  if(idx < 0 || idx >= totalTracks) idx = 0;
  trackFinished = false;   // cancella EOF stantio: evita doppi salti dopo fine naturale
  // Prova il file richiesto e, se illeggibile, avanza da solo (max un giro)
  int attempt = idx;
  for(int tried = 0; tried < totalTracks; tried++) {
    String path = tracks[attempt];
    unsigned long t0 = millis();
    bool ok = audio.connecttoFS(SD, path.c_str());
    Serial.printf("connecttoFS %lu ms: %s\n", millis() - t0, path.c_str());
    if(ok) {
      playReqMs = millis();
      modeSD           = true;
      currentTrack     = attempt;
      currentTrackName = displayOfPath(path);
      scrollOffset = 0;
      prefs.putInt("track", currentTrack);
      forceRedraw = true;
      Serial.printf("Play: %s\n", path.c_str());
      return;
    }
    Serial.printf("Salto file illeggibile: %s\n", path.c_str());
    if(++attempt >= totalTracks) attempt = 0;
  }
  Serial.println("Nessun MP3 leggibile nella SD");
}

// Salta alla prima traccia della cartella successiva/precedente (dir = +1/-1)
void jumpToFolder(int dir) {
  if(!sdAvailable || totalTracks == 0) return;
  String curFolder = folderOfPath(tracks[currentTrack]);
  int idx = currentTrack;
  for(int step = 0; step < totalTracks; step++) {
    idx += dir;
    if(idx >= totalTracks) idx = 0;
    if(idx < 0) idx = totalTracks - 1;
    if(folderOfPath(tracks[idx]) != curFolder) {
      // Vai all'inizio della nuova cartella
      if(dir > 0) {
        playTrack(idx);
      } else {
        // all'indietro: trova il primo brano di quella cartella
        String nf = folderOfPath(tracks[idx]);
        int first = idx;
        while(folderOfPath(tracks[(first - 1 + totalTracks) % totalTracks]) == nf) {
          first = (first - 1 + totalTracks) % totalTracks;
        }
        playTrack(first);
      }
      Serial.printf("Cartella: %s\n", folderOfPath(tracks[idx]).c_str());
      return;
    }
  }
}

void doSwitchToSD() {
  if(!sdAvailable || totalTracks == 0) { Serial.println("SD non disponibile o vuota"); return; }
  modeSD       = true;
  audio.stopSong();
  currentTrack = prefs.getInt("track", 0);
  if(currentTrack < 0 || currentTrack >= totalTracks) currentTrack = 0;
  doPlayTrack(currentTrack);
}

void doSwitchToRadio() {
  if(WiFi.status() != WL_CONNECTED) {
    wifiAvailable = false;
    wifiRefusedAt = millis();
    forceRedraw = true;
    Serial.println("Radio non disponibile: WiFi assente, resto in SD");
    return;
  }
  modeSD       = false;
  streamTitle  = "";
  hasTitle     = false;
  scrollOffset = 0;
  Audio::audio_info_callback = my_audio_info;
  audio.setVolume(volume);
  audio.connecttohost(stations[currentStation]);
  forceRedraw = true;
  Serial.printf("Radio: %s\n", stationNames[currentStation]);
}

// ============================================================
// FUNZIONI RICHIESTA — chiamate dal Core 0 (task UI)
// ============================================================
void changeStation(int newStation) { reqStationIndex  = newStation; reqChangeStation = true; }
void switchToSD()                  { reqSwitchToSD    = true; }
void switchToRadio()               { reqSwitchToRadio = true; }
// Anti-rimbalzo/mashing: ignora richieste troppo ravvicinate (<800 ms)
unsigned long lastSkipTime = 0;
void playTrack(int idx) {
  if(millis() - lastSkipTime < 800) return;
  lastSkipTime = millis();
  reqTrackIndex = idx; reqPlayTrack = true;
}

// ============================================================
// FETCH METEO (task separato, non blocca UI/audio)
// ============================================================
void fetchWeatherTask(void *pvParameters) {
  weatherLoading = true;
  weatherError   = "";
  const char* dayNames[] = {"Dom", "Lun", "Mar", "Mer", "Gio", "Ven", "Sab"};

  HTTPClient http;
  http.begin(String("http://api.openweathermap.org/data/2.5/weather?lat=") + OW_LAT +
             "&lon=" OW_LON "&units=metric&lang=it&appid=" OW_API_KEY);
  http.setTimeout(10000);
  int code = http.GET();
  if(code == HTTP_CODE_OK) {
    JsonDocument doc;
    String payload = http.getString();
    if(!deserializeJson(doc, payload)) {
      weatherDays[0].dayName     = "Oggi";
      weatherDays[0].tempMin     = doc["main"]["temp_min"].as<float>();
      weatherDays[0].tempMax     = doc["main"]["temp_max"].as<float>();
      weatherDays[0].description = doc["weather"][0]["description"].as<String>();
      weatherDays[0].iconCode    = doc["weather"][0]["icon"].as<String>();
      if(weatherDays[0].description.length() > 0)
        weatherDays[0].description[0] = toupper(weatherDays[0].description[0]);
    } else {
      weatherError = "Errore JSON";
      Serial.println("Meteo: Errore JSON (current)");
      http.end(); weatherLoading = false; vTaskDelete(NULL); return;
    }
  } else {
    weatherError = "HTTP " + String(code);
    Serial.printf("Meteo: %s (current)\n", weatherError.c_str());
    http.end(); weatherLoading = false; vTaskDelete(NULL); return;
  }
  http.end();

  http.begin(String("http://api.openweathermap.org/data/2.5/forecast?lat=") + OW_LAT +
             "&lon=" OW_LON "&units=metric&lang=it&cnt=40&appid=" OW_API_KEY);
  http.setTimeout(10000);
  code = http.GET();
  if(code == HTTP_CODE_OK) {
    JsonDocument doc;
    String payload = http.getString();
    if(!deserializeJson(doc, payload)) {
      struct tm timeinfo;
      getLocalTime(&timeinfo, 2000);
      int dayIdx = 1, lastMday = timeinfo.tm_mday;
      for(JsonObject item : doc["list"].as<JsonArray>()) {
        if(dayIdx > 3) break;
        time_t t = item["dt"].as<time_t>();
        struct tm *ti = localtime(&t);
        if(ti->tm_mday != lastMday) {
          weatherDays[dayIdx].dayName     = String(dayNames[ti->tm_wday]);
          weatherDays[dayIdx].tempMin     = item["main"]["temp_min"].as<float>();
          weatherDays[dayIdx].tempMax     = item["main"]["temp_max"].as<float>();
          weatherDays[dayIdx].description = item["weather"][0]["description"].as<String>();
          weatherDays[dayIdx].iconCode    = item["weather"][0]["icon"].as<String>();
          if(weatherDays[dayIdx].description.length() > 0)
            weatherDays[dayIdx].description[0] = toupper(weatherDays[dayIdx].description[0]);
          lastMday = ti->tm_mday; dayIdx++;
        }
      }
      weatherLoaded = true;
    } else weatherError = "Errore JSON";
  } else weatherError = "HTTP " + String(code);

  if(weatherError.length()) Serial.printf("Meteo: %s (forecast)\n", weatherError.c_str());
  else Serial.printf("Meteo: %s %.0f/%.0f %s\n", weatherDays[0].dayName.c_str(),
                     weatherDays[0].tempMin, weatherDays[0].tempMax,
                     weatherDays[0].description.c_str());
  http.end(); weatherLoading = false; vTaskDelete(NULL);
}

void fetchWeather() {
  if(WiFi.status() != WL_CONNECTED) {
    weatherLoaded  = false;
    weatherLoading = false;
    weatherError   = "No WiFi";
    return;
  }
  weatherLoaded = false;
  xTaskCreatePinnedToCore(fetchWeatherTask, "WeatherTask", 8192, NULL, 1, NULL, 0);
}

// ============================================================
// DISPLAY TFT ST7789 (280x240 landscape)
// ============================================================
void tftPrintCentered(String text, int y, uint8_t size, uint16_t color, uint16_t bgColor, int width = TFT_WIDTH) {
  tft.setTextSize(size);
  int charW = 6 * size;
  int textW = text.length() * charW;
  int x = (width - textW) / 2;
  if(x < 0) x = 0;
  tft.fillRect(0, y, width, 8 * size + 2, bgColor);
  tft.setTextColor(color, bgColor);
  tft.setCursor(x, y);
  tft.print(text);
}

void drawStaticLayout() {
  tft.fillScreen(COL_BG);

  // Header bar
  tft.fillRect(0, 0, TFT_WIDTH, 34, COL_HEADER_BG);
  tft.drawLine(0, 34, TFT_WIDTH, 34, COL_CYAN);

  // Linea separatrice zona volume
  tft.drawLine(0, 130, TFT_WIDTH, 130, COL_DARKGRAY);

  // Etichetta VOL
  tft.setTextColor(COL_GRAY, COL_BG);
  tft.setTextSize(1);
  tft.setCursor(4, 135);
  tft.print("VOL");

  // Linea separatrice zona info bassa
  tft.drawLine(0, 155, TFT_WIDTH, 155, COL_DARKGRAY);

  forceRedraw = false;
}

void drawBattery(int pct) {
  int bx = TFT_WIDTH - 38, by = 8;
  uint16_t col = pct > 50 ? COL_GREEN : (pct > 20 ? COL_YELLOW : COL_RED);
  tft.fillRect(bx - 24, by, 24, 14, COL_HEADER_BG);
  tft.setTextColor(col, COL_HEADER_BG);
  tft.setTextSize(1);
  tft.setCursor(bx - 24, by + 3);
  char buf[5];
  sprintf(buf, "%3d%%", pct);
  tft.print(buf);

  tft.drawRect(bx, by, 32, 14, col);
  tft.fillRect(bx + 32, by + 4, 3, 6, col);
  int fill = map(pct, 0, 100, 0, 30);
  tft.fillRect(bx + 1, by + 1, fill, 12, col);
  tft.fillRect(bx + 1 + fill, by + 1, 30 - fill, 12, COL_HEADER_BG);
}

void drawDisplay() {
  struct tm timeinfo;

  if(forceRedraw) {
    drawStaticLayout();
    lastVolume   = -1;
    lastTopLabel = "";
    lastTitle    = "";
  }

  // --- HEADER: modalita + nome stazione/SD ---
  String topLabel = modeSD
    ? "SD " + String(currentTrack + 1) + "/" + String(totalTracks)
    : String(stationNames[currentStation]);

  if(topLabel != lastTopLabel) {
    tft.fillRect(0, 0, TFT_WIDTH - 80, 34, COL_HEADER_BG);
    if(modeSD) {
      tft.setTextColor(COL_GREEN, COL_HEADER_BG);
      tft.setTextSize(1);
      tft.setCursor(4, 4);
      tft.print("[SD]");
      tft.setTextColor(COL_WHITE, COL_HEADER_BG);
      tft.setTextSize(2);
      tft.setCursor(32, 8);
    } else {
      tft.setTextColor(COL_CYAN, COL_HEADER_BG);
      tft.setTextSize(1);
      tft.setCursor(4, 4);
      tft.print("[R" + String(currentStation + 1) + "/" + String(stationCount) + "]");
      tft.setTextColor(COL_WHITE, COL_HEADER_BG);
      tft.setTextSize(2);
      tft.setCursor(4, 16);
    }
    String label = topLabel;
    if(label.length() > 14) label = label.substring(0, 14);
    tft.print(label);
    lastTopLabel = topLabel;
  }

  // --- Batteria ---
  static int           batPct  = 100;
  static unsigned long lastBat = 0;
  if(millis() - lastBat > 30000 || lastBat == 0) {
    batPct  = getBatteryPercent();
    lastBat = millis();
    drawBattery(batPct);
  }

  // --- TITOLO BRANO / NOME FILE ---
  // Se radio richiesta senza WiFi, mostra avviso per 3 s anche in SD
  String title;
  if(modeSD && millis() - (unsigned long)wifiRefusedAt < 3000 && wifiRefusedAt != 0) {
    title = "WiFi assente! Solo SD";
  } else if(modeSD) {
    title = (currentTrackName.length() > 0) ? currentTrackName : "SD vuota";
  } else if(!wifiAvailable && WiFi.status() != WL_CONNECTED) {
    title = "WiFi assente - premi NEXT";
  } else {
    title = (hasTitle && streamTitle.length() > 0) ? streamTitle : "In attesa...";
  }

  const int maxChars = 22;
  String    titleShow = title;
  if((int)title.length() > maxChars) {
    if(scrollOffset + maxChars > (int)title.length()) scrollOffset = 0;
    titleShow = title.substring(scrollOffset, scrollOffset + maxChars);
    if(millis() - lastScroll > 350) {
      scrollOffset++;
      lastScroll = millis();
    }
  } else {
    scrollOffset = 0;
  }

  if(titleShow != lastTitle) {
    tft.fillRect(0, 38, TFT_WIDTH, 20, COL_BG);
    tft.setTextColor(COL_YELLOW, COL_BG);
    tft.setTextSize(2);
    tft.setCursor(4, 40);
    tft.print(titleShow);
    lastTitle = titleShow;
  }

  // --- V-METER (radio) o BARRA AVANZAMENTO (SD) ---
  if(!modeSD) {
    int leftV  = map((int)vuLeft,  0, 255, 0, TFT_WIDTH / 2 - 2);
    int rightV = map((int)vuRight, 0, 255, 0, TFT_WIDTH / 2 - 2);
    tft.fillRect(0, 62, TFT_WIDTH / 2 - 2, 8, COL_BG);
    tft.fillRect(TFT_WIDTH / 2 - 2 - leftV, 62, leftV, 8, COL_GREEN);
    tft.fillRect(TFT_WIDTH / 2 + 2, 62, TFT_WIDTH / 2 - 2, 8, COL_BG);
    tft.fillRect(TFT_WIDTH / 2 + 2, 62, rightV, 8, COL_GREEN);
    tft.drawLine(TFT_WIDTH / 2 - 1, 62, TFT_WIDTH / 2 - 1, 70, COL_GRAY);
  } else {
    uint32_t cur = audio.getAudioCurrentTime();
    uint32_t dur = audio.getAudioFileDuration();
    if(dur > 0) {
      int prog = constrain((int)map(cur, 0, dur, 0, TFT_WIDTH - 4), 0, TFT_WIDTH - 4);
      tft.fillRect(0, 62, TFT_WIDTH, 8, COL_DARKGRAY);
      tft.fillRect(0, 62, prog, 8, COL_CYAN);
      char timeBuf[16];
      sprintf(timeBuf, "%02d:%02d / %02d:%02d", (int)(cur / 60), (int)(cur % 60), (int)(dur / 60), (int)(dur % 60));
      tft.fillRect(0, 72, TFT_WIDTH, 10, COL_BG);
      tft.setTextColor(COL_GRAY, COL_BG);
      tft.setTextSize(1);
      int tw = strlen(timeBuf) * 6;
      tft.setCursor((TFT_WIDTH - tw) / 2, 72);
      tft.print(timeBuf);
    }
  }

  // --- BARRA VOLUME ---
  if(volume != lastVolume) {
    int barW = map(volume, 0, 100, 0, TFT_WIDTH - 40);
    tft.fillRect(28, 132, TFT_WIDTH - 32, 12, COL_DARKGRAY);
    tft.fillRect(28, 132, barW, 12, COL_ORANGE);
    tft.fillRect(TFT_WIDTH - 36, 132, 36, 12, COL_BG);
    tft.setTextColor(COL_ORANGE, COL_BG);
    tft.setTextSize(1);
    char vbuf[5];
    sprintf(vbuf, "%3d%%", volume);
    tft.setCursor(TFT_WIDTH - 30, 134);
    tft.print(vbuf);
    lastVolume = volume;
  }

  // --- OROLOGIO ---
  if(getLocalTime(&timeinfo, 0)) {
    char timeBuf[6];
    sprintf(timeBuf, "%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min);
    static char lastTime[6] = "";
    if(strcmp(timeBuf, lastTime) != 0) {
      tft.setTextColor(COL_WHITE, COL_BG);
      tft.setTextSize(4);
      tft.setCursor(6, 162);
      tft.print(timeBuf);
      strcpy(lastTime, timeBuf);
    }
  }

  // --- BME280 ---
  if(bmeAvailable) {
    static float lastTemp = -999, lastHum = -999;
    if(bmeTemp != lastTemp || bmeHum != lastHum) {
      tft.fillRect(180, 158, 96, 80, COL_BG);
      tft.setTextColor(COL_ORANGE, COL_BG);
      tft.setTextSize(3);
      char tb[8];
      sprintf(tb, "%.1f", bmeTemp);
      tft.setCursor(182, 162);
      tft.print(tb);
      tft.setTextSize(2);
      tft.print("\xF7" "C");
      tft.setTextColor(COL_CYAN, COL_BG);
      tft.setTextSize(3);
      char hb[6];
      sprintf(hb, "%.0f", bmeHum);
      tft.setCursor(182, 200);
      tft.print(hb);
      tft.setTextSize(2);
      tft.print("%");
      lastTemp = bmeTemp;
      lastHum  = bmeHum;
    }
  }

  // Seconds tick
  static bool tick = false;
  static unsigned long lastTick = 0;
  if(millis() - lastTick > 1000) {
    tick = !tick;
    lastTick = millis();
    tft.fillCircle(162, 178, 3, tick ? COL_WHITE : COL_BG);
    tft.fillCircle(162, 198, 3, tick ? COL_WHITE : COL_BG);
  }
}

// ============================================================
// DISEGNA ICONA METEO VETTORIALE (32x32) con forme TFT
// ============================================================
void drawWeatherIconTFT(int x, int y, String code, int size = 32) {
  int cx = x + size / 2, cy = y + size / 2;
  int r  = size / 4;

  if(code.startsWith("01")) {
    tft.fillCircle(cx, cy, r, COL_YELLOW);
    for(int a = 0; a < 360; a += 45) {
      float rad = a * 3.14159 / 180.0;
      int x1 = cx + (r + 3) * cos(rad), y1 = cy + (r + 3) * sin(rad);
      int x2 = cx + (r + 7) * cos(rad), y2 = cy + (r + 7) * sin(rad);
      tft.drawLine(x1, y1, x2, y2, COL_YELLOW);
    }
  } else if(code.startsWith("02") || code.startsWith("03")) {
    tft.fillCircle(cx - r / 2, cy - r / 2, r - 2, COL_YELLOW);
    tft.fillRoundRect(x + 2, cy, size - 4, r + 2, r / 2, COL_WHITE);
  } else if(code.startsWith("04")) {
    tft.fillRoundRect(x + 2, cy - r / 2, size - 4, r + 4, r / 2, COL_GRAY);
  } else if(code.startsWith("09") || code.startsWith("10")) {
    tft.fillRoundRect(x + 2, cy - r, size - 4, r + 2, r / 2, COL_GRAY);
    for(int i = 0; i < 4; i++)
      tft.drawLine(x + 6 + i * 7, cy + 6, x + 4 + i * 7, cy + 13, COL_CYAN);
  } else if(code.startsWith("11")) {
    tft.fillRoundRect(x + 2, cy - r, size - 4, r + 2, r / 2, COL_GRAY);
    tft.fillTriangle(cx, cy + 4, cx - 6, cy + 14, cx + 2, cy + 14, COL_YELLOW);
    tft.fillTriangle(cx + 2, cy + 10, cx - 4, cy + 20, cx + 4, cy + 20, COL_YELLOW);
  } else if(code.startsWith("13")) {
    tft.fillRoundRect(x + 2, cy - r, size - 4, r + 2, r / 2, COL_GRAY);
    for(int i = 0; i < 4; i++) {
      tft.drawPixel(x + 6 + i * 7, cy + 10, COL_WHITE);
      tft.fillCircle(x + 6 + i * 7, cy + 10, 2, COL_WHITE);
    }
  } else if(code.startsWith("50")) {
    for(int i = 0; i < 4; i++)
      tft.drawLine(x + 2, cy - 6 + i * 5, x + size - 2, cy - 6 + i * 5, COL_GRAY);
  } else {
    tft.fillRoundRect(x + 2, cy - r / 2, size - 4, r + 4, r / 2, COL_GRAY);
  }
}

// ============================================================
// DISPLAY METEO TFT
// ============================================================
void drawMeteo() {
  static int  lastMeteoDay = -1;
  static bool lastLoading  = false;

  bool needRedraw = forceRedraw || (lastMeteoDay != meteoDay) ||
                   (lastLoading != weatherLoading);
  if(!needRedraw) return;

  tft.fillScreen(COL_BG);
  forceRedraw  = false;
  lastMeteoDay = meteoDay;
  lastLoading  = weatherLoading;

  // Header
  tft.fillRect(0, 0, TFT_WIDTH, 34, COL_HEADER_BG);
  tft.drawLine(0, 34, TFT_WIDTH, 34, COL_CYAN);
  tftPrintCentered(String(OW_CITY) + " - Meteo", 8, 2, COL_CYAN, COL_HEADER_BG);

  if(weatherLoading) {
    tftPrintCentered("Caricamento...", 110, 2, COL_YELLOW, COL_BG);
    return;
  }
  if(weatherError.length() > 0) {
    tftPrintCentered("Errore: " + weatherError, 100, 2, COL_RED, COL_BG);
    tftPrintCentered("Long press PREV per uscire", 130, 1, COL_GRAY, COL_BG);
    return;
  }
  if(!weatherLoaded) {
    tftPrintCentered("Nessun dato", 110, 2, COL_GRAY, COL_BG);
    return;
  }

  DayWeather &d = weatherDays[meteoDay];

  // Icona meteo grande (48x48) a sinistra
  drawWeatherIconTFT(20, 50, d.iconCode, 48);

  // Nome giorno grande
  tft.setTextColor(COL_YELLOW, COL_BG);
  tft.setTextSize(3);
  tft.setCursor(90, 50);
  tft.print(d.dayName);

  // Temp min/max
  char tempStr[20];
  sprintf(tempStr, "%.0f", d.tempMin);
  tft.setTextColor(COL_CYAN, COL_BG);
  tft.setTextSize(3);
  tft.setCursor(90, 85);
  tft.print(tempStr);
  tft.setTextColor(COL_GRAY, COL_BG);
  tft.setTextSize(2);
  tft.print(" / ");
  sprintf(tempStr, "%.0f", d.tempMax);
  tft.setTextColor(COL_ORANGE, COL_BG);
  tft.setTextSize(3);
  tft.print(tempStr);
  tft.setTextColor(COL_WHITE, COL_BG);
  tft.setTextSize(2);
  tft.print(" \xF7" "C");

  // Descrizione
  tft.setTextColor(COL_WHITE, COL_BG);
  tft.setTextSize(2);
  int descX = (TFT_WIDTH - d.description.length() * 12) / 2;
  if(descX < 4) descX = 4;
  tft.setCursor(descX, 135);
  tft.print(d.description);

  // Separatore
  tft.drawLine(0, 165, TFT_WIDTH, 165, COL_DARKGRAY);

  // Navigazione giorni in basso — 4 box
  for(int i = 0; i < 4; i++) {
    int bx = 14 + i * 64;
    uint16_t col = (i == meteoDay) ? COL_CYAN : COL_GRAY;
    uint16_t bgc = (i == meteoDay) ? 0x0418   : COL_BG;
    tft.fillRoundRect(bx, 172, 54, 56, 6, bgc);
    tft.drawRoundRect(bx, 172, 54, 56, 6, col);
    tft.setTextColor(col, bgc);
    tft.setTextSize(1);
    int tx = bx + (54 - weatherDays[i].dayName.length() * 6) / 2;
    tft.setCursor(tx, 178);
    tft.print(weatherDays[i].dayName);
    drawWeatherIconTFT(bx + 11, 188, weatherDays[i].iconCode, 24);
    tft.setTextColor(col, bgc);
    tft.setTextSize(1);
    char t[8];
    sprintf(t, "%.0f\xF7", weatherDays[i].tempMax);
    tft.setCursor(bx + (54 - strlen(t) * 6) / 2, 215);
    tft.print(t);
  }
}

// ============================================================
// GESTIONE PULSANTI
// ============================================================
void handleButtons() {

  // --- Volume + / Fast Forward (long press in modalita SD) ---
  bool up = digitalRead(VOL_UP);
  if(lastUp == HIGH && up == LOW) {
    upPressTime  = millis();
    upLongActive = false;
  }
  if(up == LOW && !modeMeteo) {
    if(modeSD && !upLongActive && millis() - upPressTime >= LONG_PRESS_MS)
      upLongActive = true;
    if(modeSD && upLongActive) {
      static unsigned long lastFF = 0;
      if(millis() - lastFF > 400) {
        uint32_t current  = audio.getAudioCurrentTime();
        uint32_t duration = audio.getAudioFileDuration();
        uint32_t newPos   = current + 5;
        if(newPos >= duration) {
          trackFinished = true;
        } else {
          uint32_t bitrate = audio.getBitRate();
          if(bitrate > 0)
            audio.setAudioFilePosition((bitrate / 8) * newPos);
        }
        lastFF = millis();
      }
    }
  }
  if(lastUp == LOW && up == HIGH) {
    if(!upLongActive && !modeMeteo) {
      volume += 5;
      if(volume > 100) volume = 100;
      audio.setVolume(volume);
      prefs.putInt("volume", volume);
    }
    upLongActive = false;
  }
  lastUp = up;

  // --- Volume - / cartella precedente (long press in modalita SD) ---
  bool down = digitalRead(VOL_DOWN);
  if(lastDown == HIGH && down == LOW) {
    downPressTime  = millis();
    downLongActive = false;
  }
  if(down == LOW && modeSD && !modeMeteo && !downLongActive &&
     millis() - downPressTime >= LONG_PRESS_MS) {
    downLongActive = true;
    jumpToFolder(-1);   // cartella precedente
  }
  if(lastDown == LOW && down == HIGH) {
    if(!downLongActive && !modeMeteo) {
      volume -= 5;
      if(volume < 0) volume = 0;
      audio.setVolume(volume);
      prefs.putInt("volume", volume);
    }
    downLongActive = false;
  }
  lastDown = down;

  // --- STATION_NEXT: short press = avanti, long press = cambia modalita ---
  bool nxt = digitalRead(STATION_NEXT);
  if(lastNext == HIGH && nxt == LOW) {
    nextPressTime = millis();
    nextHandled   = false;
  }
  if(nxt == LOW && !nextHandled && !modeMeteo) {
    if(millis() - nextPressTime >= LONG_PRESS_MS) {
      nextHandled = true;
      if(modeSD) switchToRadio();
      else       switchToSD();
    }
  }
  if(lastNext == LOW && nxt == HIGH && !nextHandled && !modeMeteo) {
    if(modeSD) {
      int next = currentTrack + 1;
      if(next >= totalTracks) next = 0;
      playTrack(next);
    } else {
      int next = currentStation + 1;
      if(next >= stationCount) next = 0;
      changeStation(next);
    }
  }
  lastNext = nxt;

  // --- STATION_PREV: short = indietro/giorno succ.; long = meteo (radio) o cartella succ. (SD) ---
  bool prv = digitalRead(STATION_PREV);
  if(lastPrev == HIGH && prv == LOW) {
    prevPressTime = millis();
    prevHandled   = false;
  }
  if(prv == LOW && !prevHandled &&
     millis() - prevPressTime >= LONG_PRESS_MS) {
    prevHandled = true;
    if(modeMeteo) {
      modeMeteo = false; forceRedraw = true;            // esci meteo
    } else if(!modeSD) {
      modeMeteo = true; meteoDay = 0; forceRedraw = true; fetchWeather();  // entra meteo (da radio)
    } else {
      jumpToFolder(+1);   // in SD: cartella successiva
    }
  }
  if(lastPrev == LOW && prv == HIGH && !prevHandled) {
    if(modeMeteo) { meteoDay = (meteoDay + 1) % 4; forceRedraw = true; }  // giorno successivo
    if(modeSD) {
      int prev = currentTrack - 1;
      if(prev < 0) prev = totalTracks - 1;
      playTrack(prev);
    } else {
      int prev = currentStation - 1;
      if(prev < 0) prev = stationCount - 1;
      changeStation(prev);
    }
  }
  lastPrev = prv;
}

// ============================================================
// TASK UI — Core 0
// ============================================================
void uiTask(void *pvParameters) {
  for(;;) {
    handleButtons();

    // Lettura BME280 ogni 10 secondi
    if(bmeAvailable && millis() - lastBmeRead > 10000) {
      bmeTemp     = bme.readTemperature();
      bmeHum      = bme.readHumidity();
      lastBmeRead = millis();
      Serial.printf("Temp: %.1f°C  Hum: %.0f%%\n", bmeTemp, bmeHum);
    }

    if(millis() - lastDisplay > 400) {
      // TFT e SD condividono lo SPI: mentre un brano si carica non toccare
      // il display, altrimenti i redraw affamano la lettura e l'avvio fallisce.
      bool loading = playReqMs && (millis() - (unsigned long)playReqMs < 9500);
      if(!loading) {
        if(modeMeteo) drawMeteo();
        else          drawDisplay();
      }
      lastDisplay = millis();
    }

    // Riconnessione WiFi in background: se cade o non c'era, riprova
    // senza bloccare i pulsanti (wifiMulti.run() non e' bloccante qui).
    static unsigned long lastWifiRetry = 0;
    if(millis() - lastWifiRetry > 15000) {
      lastWifiRetry = millis();
      if(WiFi.status() != WL_CONNECTED) {
        wifiAvailable = false;
        wifiMulti.run();
      } else if(!wifiAvailable) {
        wifiAvailable = true;
        configTime(3600, 0, "pool.ntp.org");
        forceRedraw = true;
        Serial.println("WiFi (ri)connesso: " + WiFi.localIP().toString());
      }
    }

    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
}

// ============================================================
// SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("=== AVVIO ===");

  pinMode(VOL_UP,       INPUT_PULLUP);
  pinMode(VOL_DOWN,     INPUT_PULLUP);
  pinMode(STATION_NEXT, INPUT_PULLUP);
  pinMode(STATION_PREV, INPUT_PULLUP);
  pinMode(BAT_PIN,      INPUT);
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  // I2C (solo BME280)
  Wire.begin(SDA_PIN, SCL_PIN);

  // SPI condiviso per TFT + SD
  SPI.begin(SD_SCK, SD_MISO, SD_MOSI);

  // TFT ST7789
  tft.init(TFT_HEIGHT, TFT_WIDTH);   // width, height per landscape
  tft.setRotation(1);                // landscape 280x240
  tft.fillScreen(COL_BG);
  tft.setTextWrap(false);

  // Splash screen
  tft.setTextColor(COL_CYAN, COL_BG);
  tft.setTextSize(3);
  tft.setCursor(40, 80);
  tft.print("WebRadio");
  tft.setTextColor(COL_GRAY, COL_BG);
  tft.setTextSize(1);
  tft.setCursor(70, 120);
  tft.print("ESP32-S3 by Matteo");
  tft.setCursor(80, 135);
  tft.print("Avvio in corso...");

  // BME280 (indirizzo default 0x76, alcuni moduli usano 0x77)
  if(bme.begin(0x76)) {
    bmeAvailable = true;
    bmeTemp      = bme.readTemperature();
    bmeHum       = bme.readHumidity();
    lastBmeRead  = millis();
    Serial.printf("BME280 OK - Temp: %.1f°C  Hum: %.0f%%\n", bmeTemp, bmeHum);
  } else if(bme.begin(0x77)) {
    bmeAvailable = true;
    bmeTemp      = bme.readTemperature();
    bmeHum       = bme.readHumidity();
    lastBmeRead  = millis();
    Serial.printf("BME280 OK (0x77) - Temp: %.1f°C  Hum: %.0f%%\n", bmeTemp, bmeHum);
  } else {
    Serial.println("BME280 non trovato");
  }

  // WiFi (con fallback su secondo AP, NON bloccante: timeout poi solo SD)
  tft.setTextColor(COL_YELLOW, COL_BG);
  tft.setCursor(70, 155);
  tft.print("Connessione WiFi...");
  wifiMulti.addAP("YOUR_WIFI_SSID_1", "YOUR_WIFI_PASSWORD_1");
  wifiMulti.addAP("YOUR_WIFI_SSID_2", "YOUR_WIFI_PASSWORD_2");
  Serial.print("Connessione WiFi");
  unsigned long wifiT0 = millis();
  while(wifiMulti.run() != WL_CONNECTED && millis() - wifiT0 < WIFI_TIMEOUT_MS) {
    delay(500);
    Serial.print(".");
  }
  if(WiFi.status() == WL_CONNECTED) {
    wifiAvailable = true;
    Serial.println("\nWiFi OK: " + WiFi.localIP().toString());
    Serial.println("Rete: " + WiFi.SSID());
    tft.setTextColor(COL_GREEN, COL_BG);
    tft.setCursor(70, 165);
    tft.print("WiFi: " + WiFi.SSID().substring(0, 18));
    tft.setTextColor(COL_GREEN, COL_BG);
    tft.setCursor(70, 175);
    tft.print("IP: " + WiFi.localIP().toString());
    // Orologio solo se c'e' rete
    configTime(3600, 0, "pool.ntp.org");
  } else {
    wifiAvailable = false;
    Serial.println("\nWiFi assente: avvio in modalita' SD");
    tft.setTextColor(COL_RED, COL_BG);
    tft.setCursor(70, 165);
    tft.print("WiFi assente!");
    tft.setTextColor(COL_YELLOW, COL_BG);
    tft.setCursor(70, 175);
    tft.print("Solo SD");
  }

  // SD a 16 MHz (il default 4 MHz rende lentissimo l'avvio dei brani;
  // bus condiviso con TFT: le transaction SPI arbitrano gli accessi)
  if(SD.begin(SD_CS, SPI, 16000000)) {
    sdAvailable = true;
    Serial.println("SD OK");
    scanSD();
    tft.setTextColor(COL_GREEN, COL_BG);
    tft.setCursor(70, 190);
    tft.print("SD OK - " + String(totalTracks) + " MP3");
  } else {
    Serial.println("SD non trovata - solo radio");
    tft.setTextColor(COL_RED, COL_BG);
    tft.setCursor(70, 190);
    tft.print("SD non trovata");
  }
  delay(2500);   // lascia leggere SSID + IP sul display

  // Audio I2S
  audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
  audio.settings.VU_LEVEL = true;  // abilita VU-meter (eventi evt_vu)

  // Carica impostazioni salvate
  prefs.begin("webradio", false);
  currentStation = prefs.getInt("station", 0);
  volume         = prefs.getInt("volume", 10);
  Serial.printf("Ripristino stazione: %d, volume: %d\n", currentStation, volume);

  audio.setVolume(volume);
  Audio::audio_info_callback = my_audio_info;
  if(!wifiAvailable) {
    // Senza WiFi: parte il lettore MP3, la radio resta raggiungibile
    // con NEXT lungo (mostra "WiFi assente" se ancora offline)
    if(sdAvailable && totalTracks > 0) {
      int t = prefs.getInt("track", 0);
      if(t < 0 || t >= totalTracks) t = 0;
      doPlayTrack(t);
    } else {
      Serial.println("Niente WiFi e niente SD: in attesa di rete...");
    }
  } else {
    audio.connecttohost(stations[currentStation]);
  }

  // Mutex e task UI sul Core 0
  stateMutex = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(
    uiTask,     // funzione
    "UI Task",  // nome
    8192,       // stack size
    NULL,       // parametri
    1,          // priorita
    NULL,       // handle
    0           // Core 0
  );
}

// ============================================================
// LOOP — Core 1 (solo audio)
// ============================================================
void loop() {
  audio.loop();

  // Esegui richieste arrivate dal Core 0
  if(reqChangeStation) { reqChangeStation = false; doChangeStation(reqStationIndex); }
  if(reqSwitchToSD)    { reqSwitchToSD    = false; doSwitchToSD();                  }
  if(reqSwitchToRadio) { reqSwitchToRadio = false; doSwitchToRadio();               }
  if(reqPlayTrack)     { reqPlayTrack     = false; doPlayTrack(reqTrackIndex);       }

  // Fine brano SD -> traccia successiva
  if(modeSD && trackFinished) {
    trackFinished = false;
    int next = currentTrack + 1;
    if(next >= totalTracks) next = 0;
    delay(500);
    doPlayTrack(next);
  }

  // Watchdog avvio brano: la lib impiega fino a 8 s per dichiarare un file
  // illeggibile ("audioHeader reading timeout") restando poi muta senza EOF.
  // Se dopo 6 s non e' arrivato "stream ready", salta avanti da solo.
  // (Con display congelato i file sani partono in <1 s, quindi 6 s e' margine ampio.)
  if(modeSD && playReqMs && millis() - playReqMs > 6000) {
    playReqMs = 0;
    Serial.println("Timeout avvio brano, salto al successivo");
    int next = currentTrack + 1;
    if(next >= totalTracks) next = 0;
    doPlayTrack(next);
  }

  // Telecomando seriale minimale (test/debug): n=avanti, p=indietro,
  // m=toggle radio/SD, f=cartella succ., b=cartella prec.
  if(Serial.available()) {
    char c = Serial.read();
    while(Serial.available()) Serial.read();   // scarta resto riga
    if(c == 'n' || c == 'N') {
      if(modeSD) { int t = currentTrack + 1; if(t >= totalTracks) t = 0; playTrack(t); }
      else       { int s = currentStation + 1; if(s >= stationCount) s = 0; changeStation(s); }
    } else if(c == 'p' || c == 'P') {
      if(modeSD) { int t = currentTrack - 1; if(t < 0) t = totalTracks - 1; playTrack(t); }
      else       { int s = currentStation - 1; if(s < 0) s = stationCount - 1; changeStation(s); }
    } else if(c == 'm' || c == 'M') {
      if(modeSD) switchToRadio(); else switchToSD();
    } else if(c == 'f' || c == 'F') {
      if(modeSD) jumpToFolder(+1);
    } else if(c == 'b' || c == 'B') {
      if(modeSD) jumpToFolder(-1);
    } else if(c == 'w' || c == 'W') {
      if(modeMeteo) { modeMeteo = false; forceRedraw = true; }
      else if(!modeSD) { modeMeteo = true; meteoDay = 0; forceRedraw = true; fetchWeather(); }
    }
  }
}
