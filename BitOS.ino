#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include <time.h>
#include <ESP8266WebServer.h>
#include <DNSServer.h>

#define FLASH_BUTTON 0

// =====================================================
// BITOS CONFIG
// =====================================================
const char* WIFI_SSID = "NODE-02";
const char* WIFI_PASS = "Szeretemapelmenyit";
const char* TZ_INFO   = "CET-1CEST,M3.5.0/2,M10.5.0/3";

// Screen / layout
const int SCREEN_W = 128;
const int SCREEN_H = 64;

const int STATUS_BAR_H = 16;
const int CONTENT_TOP  = STATUS_BAR_H + 7;
const int ROW_H        = 10;
const int FOOTER_Y     = 62;

const int APPS_PER_PAGE = 3;

// =====================================================
// OLED
// =====================================================
U8G2_SSD1306_128X64_NONAME_F_HW_I2C screen(U8G2_R0, U8X8_PIN_NONE);

// =====================================================
// INPUT STATE
// =====================================================
bool lastButtonReading = HIGH;
bool buttonPressed = false;
unsigned long buttonDebounceTime = 0;
const unsigned long debounceDelay = 30;

int tapCount = 0;
unsigned long lastTapTime = 0;
const unsigned long doubleTapWindow = 350;

bool longPressHandled = false;
unsigned long pressStartTime = 0;
const unsigned long longPressTime = 700;

// =====================================================
// GLOBAL TIMERS
// =====================================================
unsigned long lastDrawTime = 0;
const unsigned long drawInterval = 50;

unsigned long lastWifiAttempt = 0;
const unsigned long wifiRetryInterval = 5000;

// =====================================================
// SYSTEM MODES
// =====================================================
enum SystemMode {
  MODE_HOME,
  MODE_APP
};

SystemMode systemMode = MODE_HOME;

// =====================================================
// SYSTEM CONFIG
// =====================================================
struct SystemConfig {
  String fakeApSsid;
  String fakeApPass;

  bool enableFakeWifi;
  bool enableRadar;
  bool enableMeter;
  bool enableCaptiveWifi;
};

SystemConfig config;

void setDefaultConfig() {
  config.fakeApSsid = "Budapest_FreeWiFi_1074";
  config.fakeApPass = "BudPest1074";
  config.enableFakeWifi = true;
  config.enableCaptiveWifi = true;
  config.enableRadar = true;
  config.enableMeter = true;
}

String boolToString(bool v) {
  return v ? "1" : "0";
}

bool stringToBool(const String& v) {
  return (v == "1" || v == "true" || v == "TRUE" || v == "on" || v == "ON");
}

void saveConfig() {
  File f = LittleFS.open("/bitos.cfg", "w");
  if (!f) return;

  f.println("fakeApSsid=" + config.fakeApSsid);
  f.println("fakeApPass=" + config.fakeApPass);
  f.println("enableFakeWifi=" + boolToString(config.enableFakeWifi));
  f.println("enableRadar=" + boolToString(config.enableRadar));
  f.println("enableMeter=" + boolToString(config.enableMeter));
  f.println("enableCaptiveWifi=" + boolToString(config.enableCaptiveWifi));
  f.close();
}

void loadConfig() {
  setDefaultConfig();

  if (!LittleFS.exists("/bitos.cfg")) {
    saveConfig();
    return;
  }

  File f = LittleFS.open("/bitos.cfg", "r");
  if (!f) return;

  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();

    if (line.length() == 0) continue;

    int eq = line.indexOf('=');
    if (eq < 0) continue;

    String key = line.substring(0, eq);
    String value = line.substring(eq + 1);
    key.trim();
    value.trim();

    if (key == "fakeApSsid") config.fakeApSsid = value;
    else if (key == "fakeApPass") config.fakeApPass = value;
    else if (key == "enableFakeWifi") config.enableFakeWifi = stringToBool(value);
    else if (key == "enableRadar") config.enableRadar = stringToBool(value);
    else if (key == "enableMeter") config.enableMeter = stringToBool(value);
    else if (key == "enableCaptiveWifi") config.enableCaptiveWifi = stringToBool(value);
  }

  f.close();

  if (config.fakeApSsid.length() == 0) config.fakeApSsid = "Budapest_FreeWiFi_1074";
  if (config.fakeApPass.length() < 8) config.fakeApPass = "BudPest1074";
}

// =====================================================
// APP INTERFACE
// =====================================================
struct App {
  const char* id;
  const char* title;
  void (*enter)();
  void (*exit)();
  void (*update)();
  void (*draw)();
  bool (*onSingleTap)();
  bool (*onDoubleTap)();
  bool (*onLongPress)();
};

// Forward declarations
void captiveWifiEnter();
void captiveWifiExit();
void captiveWifiUpdate();
void captiveWifiDraw();
bool captiveWifiSingleTap();
bool captiveWifiLongPress();

void fakeWifiEnter();
void fakeWifiExit();
void fakeWifiUpdate();
void fakeWifiDraw();

void radarEnter();
void radarExit();
void radarUpdate();
void radarDraw();

void meterEnter();
void meterExit();
void meterUpdate();
void meterDraw();

void settingsEnter();
void settingsExit();
void settingsUpdate();
void settingsDraw();
bool settingsSingleTap();
bool settingsDoubleTap();
bool settingsLongPress();

// =====================================================
// APPS
// =====================================================
App appCaptiveWifi = {
  "captivewifi",
  "Captive WiFi",
  captiveWifiEnter,
  captiveWifiExit,
  captiveWifiUpdate,
  captiveWifiDraw,
  captiveWifiSingleTap,
  nullptr,
  captiveWifiLongPress
};

App appFakeWifi = {
  "fakewifi",
  "Fake WiFi",
  fakeWifiEnter,
  fakeWifiExit,
  fakeWifiUpdate,
  fakeWifiDraw,
  nullptr,
  nullptr,
  nullptr
};

App appRadar = {
  "radar",
  "WiFi Radar",
  radarEnter,
  radarExit,
  radarUpdate,
  radarDraw,
  nullptr,
  nullptr,
  nullptr
};

App appMeter = {
  "meter",
  "WiFi Meter",
  meterEnter,
  meterExit,
  meterUpdate,
  meterDraw,
  nullptr,
  nullptr,
  nullptr
};

App appSettings = {
  "settings",
  "Settings",
  settingsEnter,
  settingsExit,
  settingsUpdate,
  settingsDraw,
  settingsSingleTap,
  settingsDoubleTap,
  settingsLongPress
};

const int MAX_INSTALLED_APPS = 8;
App* installedApps[MAX_INSTALLED_APPS];
int installedAppCount = 0;

// =====================================================
// HOME STATE
// =====================================================
int currentPage = 0;
int selectedIndex = 0;

// =====================================================
// ACTIVE APP
// =====================================================
App* activeApp = nullptr;

// =====================================================
// HELPERS
// =====================================================
void drawLine(int y, const String& text) {
  screen.drawStr(0, y, text.c_str());
}

void drawCentered(int y, const String& text) {
  int w = screen.getStrWidth(text.c_str());
  int x = (SCREEN_W - w) / 2;
  screen.drawStr(x, y, text.c_str());
}

String trimText(const String& text, int maxChars) {
  if ((int)text.length() <= maxChars) return text;
  return text.substring(0, maxChars - 1) + "~";
}

int signalQuality(int rssi) {
  if (rssi <= -100) return 0;
  if (rssi >= -50) return 100;
  return 2 * (rssi + 100);
}

int rssiToBars(int rssi) {
  if (rssi >= -50) return 5;
  if (rssi >= -60) return 4;
  if (rssi >= -70) return 3;
  if (rssi >= -80) return 2;
  if (rssi >= -90) return 1;
  return 0;
}

void drawSignalMeter(int x, int baselineY, int bars) {
  const int barWidth = 3;
  const int gap = 2;

  for (int i = 0; i < 5; i++) {
    int h = 2 + i * 2;
    int barX = x + i * (barWidth + gap);
    int barY = baselineY - h;

    screen.drawFrame(barX, barY, barWidth, h);
    if (i < bars) {
      screen.drawBox(barX, barY, barWidth, h);
    }
  }
}

void connectStationWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
}

void ensureStationWiFiConnected() {
  if (WiFi.getMode() != WIFI_STA) return;

  if (WiFi.status() != WL_CONNECTED && millis() - lastWifiAttempt >= wifiRetryInterval) {
    lastWifiAttempt = millis();
    WiFi.disconnect();
    connectStationWiFi();
  }
}

String connectionStatus() {
  wl_status_t status = WiFi.status();

  if (status == WL_CONNECTED) return "CONNECTED";
  if (status == WL_NO_SSID_AVAIL) return "NO SSID";
  if (status == WL_CONNECT_FAILED) return "BAD PASS";
  if (status == WL_DISCONNECTED) return "DISCONNECTED";
  return "CONNECTING";
}

int totalPages() {
  if (installedAppCount <= 0) return 1;
  return (installedAppCount + APPS_PER_PAGE - 1) / APPS_PER_PAGE;
}

// =====================================================
// TIME / STATUS BAR
// =====================================================
void initClock() {
  configTime(TZ_INFO, "pool.ntp.org", "time.nist.gov");
}

bool timeValid() {
  time_t now = time(nullptr);
  return now > 1577836800;
}

String currentTimeString() {
  if (!timeValid()) return "--:--";

  time_t now = time(nullptr);
  struct tm* t = localtime(&now);

  char buf[6];
  snprintf(buf, sizeof(buf), "%02d:%02d", t->tm_hour, t->tm_min);
  return String(buf);
}

void drawWifiIcon(int x, int baselineY, int bars) {
  for (int i = 0; i < 4; i++) {
    int h = i + 2;
    int bx = x + i * 3;
    int by = baselineY - h;
    screen.drawFrame(bx, by, 2, h);
    if (i < bars) {
      screen.drawBox(bx, by, 2, h);
    }
  }
}

void drawStatusBar() {
  screen.drawBox(0, 0, SCREEN_W, STATUS_BAR_H);
  screen.setDrawColor(0);

  const int textBaseline = 13;
  int bars = 0;

  if (WiFi.getMode() == WIFI_AP) {
    bars = 4;
  } else if (WiFi.status() == WL_CONNECTED) {
    int q = signalQuality(WiFi.RSSI());
    bars = q / 25;
    if (bars > 4) bars = 4;
  }

  drawWifiIcon(2, textBaseline, bars);

  String timeText = currentTimeString();
  int timeW = screen.getStrWidth(timeText.c_str());
  screen.drawStr((SCREEN_W - timeW) / 2, textBaseline, timeText.c_str());

  String rightText = (systemMode == MODE_HOME)
    ? String(currentPage + 1) + "/" + String(totalPages())
    : "APP";

  int rightW = screen.getStrWidth(rightText.c_str());
  screen.drawStr(SCREEN_W - rightW - 2, textBaseline, rightText.c_str());

  screen.setDrawColor(1);
  screen.drawHLine(0, STATUS_BAR_H - 1, SCREEN_W);
}

// =====================================================
// APP REGISTRY BUILD
// =====================================================
void rebuildInstalledApps() {
  installedAppCount = 0;

  if (config.enableFakeWifi && installedAppCount < MAX_INSTALLED_APPS) {
    installedApps[installedAppCount++] = &appFakeWifi;
  }

  if (config.enableCaptiveWifi && installedAppCount < MAX_INSTALLED_APPS) {
    installedApps[installedAppCount++] = &appCaptiveWifi;
  }

  if (config.enableRadar && installedAppCount < MAX_INSTALLED_APPS) {
    installedApps[installedAppCount++] = &appRadar;
  }

  if (config.enableMeter && installedAppCount < MAX_INSTALLED_APPS) {
    installedApps[installedAppCount++] = &appMeter;
  }

  if (installedAppCount < MAX_INSTALLED_APPS) {
    installedApps[installedAppCount++] = &appSettings;
  }

  if (selectedIndex >= installedAppCount) selectedIndex = installedAppCount - 1;
  if (selectedIndex < 0) selectedIndex = 0;

  currentPage = selectedIndex / APPS_PER_PAGE;
}

// =====================================================
// HOME SCREEN
// =====================================================
void normalizeSelection() {
  if (installedAppCount <= 0) {
    selectedIndex = 0;
    currentPage = 0;
    return;
  }

  if (selectedIndex < 0) selectedIndex = 0;
  if (selectedIndex >= installedAppCount) selectedIndex = installedAppCount - 1;

  currentPage = selectedIndex / APPS_PER_PAGE;
}

void nextAppSelection() {
  if (installedAppCount <= 0) return;

  selectedIndex++;
  if (selectedIndex >= installedAppCount) selectedIndex = 0;
  normalizeSelection();
}

void nextPageSelection() {
  if (installedAppCount <= 0) return;

  currentPage++;
  if (currentPage >= totalPages()) currentPage = 0;

  int start = currentPage * APPS_PER_PAGE;
  if (start < installedAppCount) selectedIndex = start;
}

void drawHomeScreen() {
  int start = currentPage * APPS_PER_PAGE;
  int end = min(start + APPS_PER_PAGE, installedAppCount);

  for (int i = start; i < end; i++) {
    int row = i - start;
    int y = CONTENT_TOP + row * ROW_H;

    if (i == selectedIndex) {
      screen.drawBox(0, y - 7, SCREEN_W, 9);
      screen.setDrawColor(0);
      drawLine(y, "> " + String(installedApps[i]->title));
      screen.setDrawColor(1);
    } else {
      drawLine(y, "  " + String(installedApps[i]->title));
    }
  }

  drawLine(FOOTER_Y, "Tap next 2x open hold page");
}

// =====================================================
// APP NAVIGATION
// =====================================================
void openSelectedApp() {
  if (selectedIndex < 0 || selectedIndex >= installedAppCount) return;

  activeApp = installedApps[selectedIndex];
  systemMode = MODE_APP;

  if (activeApp && activeApp->enter) {
    activeApp->enter();
  }
}

void closeActiveApp() {
  if (activeApp && activeApp->exit) {
    activeApp->exit();
  }

  activeApp = nullptr;
  systemMode = MODE_HOME;
}

// =====================================================
// INPUT ACTIONS
// =====================================================
void handleSingleTap() {
  if (systemMode == MODE_HOME) {
    nextAppSelection();
    return;
  }

  if (activeApp && activeApp->onSingleTap && activeApp->onSingleTap()) return;
  closeActiveApp();
}

void handleDoubleTap() {
  if (systemMode == MODE_HOME) {
    openSelectedApp();
    return;
  }

  if (activeApp && activeApp->onDoubleTap && activeApp->onDoubleTap()) return;
}

void handleLongPress() {
  if (systemMode == MODE_HOME) {
    nextPageSelection();
    return;
  }

  if (activeApp && activeApp->onLongPress && activeApp->onLongPress()) return;
  closeActiveApp();
}

// =====================================================
// BUTTON DETECTION
// =====================================================
void updateButton() {
  bool reading = digitalRead(FLASH_BUTTON);

  if (reading != lastButtonReading) {
    buttonDebounceTime = millis();
  }

  if ((millis() - buttonDebounceTime) > debounceDelay) {
    if (!buttonPressed && reading == LOW) {
      buttonPressed = true;
      pressStartTime = millis();
      longPressHandled = false;
    }

    if (buttonPressed && reading == LOW && !longPressHandled) {
      if (millis() - pressStartTime >= longPressTime) {
        longPressHandled = true;
        tapCount = 0;
        handleLongPress();
      }
    }

    if (buttonPressed && reading == HIGH) {
      buttonPressed = false;

      if (!longPressHandled) {
        tapCount++;
        lastTapTime = millis();
      }
    }
  }

  lastButtonReading = reading;

  if (tapCount > 0 && (millis() - lastTapTime > doubleTapWindow)) {
    if (tapCount == 1) {
      handleSingleTap();
    } else {
      handleDoubleTap();
    }
    tapCount = 0;
  }
}

// =====================================================
// APP: FAKE WIFI
// =====================================================
bool fakeWifiRunning = false;
unsigned long fakeWifiClientRefresh = 0;
const unsigned long fakeWifiClientRefreshInterval = 1000;
int fakeWifiClientCount = 0;

void fakeWifiEnter() {
  WiFi.disconnect();
  delay(100);
  WiFi.mode(WIFI_AP);

  IPAddress local_ip(192, 168, 4, 1);
  IPAddress gateway(192, 168, 4, 1);
  IPAddress subnet(255, 255, 255, 0);
  WiFi.softAPConfig(local_ip, gateway, subnet);

  fakeWifiRunning = WiFi.softAP(config.fakeApSsid.c_str(), config.fakeApPass.c_str());
  fakeWifiClientCount = WiFi.softAPgetStationNum();
  fakeWifiClientRefresh = millis();
}

void fakeWifiExit() {
  WiFi.softAPdisconnect(true);
  fakeWifiRunning = false;
  delay(100);
  connectStationWiFi();
}

void fakeWifiUpdate() {
  if (millis() - fakeWifiClientRefresh >= fakeWifiClientRefreshInterval) {
    fakeWifiClientRefresh = millis();
    fakeWifiClientCount = WiFi.softAPgetStationNum();
  }
}

void fakeWifiDraw() {
  drawLine(CONTENT_TOP, "SSID: " + trimText(config.fakeApSsid, 16));
  drawLine(CONTENT_TOP + ROW_H, "PASS: " + trimText(config.fakeApPass, 16));

  if (fakeWifiRunning) {
    drawLine(CONTENT_TOP + ROW_H * 2, "IP: " + WiFi.softAPIP().toString());
    drawLine(CONTENT_TOP + ROW_H * 3, "Clients: " + String(fakeWifiClientCount));
  } else {
    drawLine(CONTENT_TOP + ROW_H * 2, "AP start failed");
  }

  drawLine(FOOTER_Y, "Tap back");
}

// =====================================================
// APP: CAPTIVE WIFI
// =====================================================
DNSServer captiveDns;
ESP8266WebServer captiveServer(80);

bool captiveWifiRunning = false;
int captiveClientCount = 0;
unsigned long captiveClientRefresh = 0;
const unsigned long captiveClientRefreshInterval = 1000;

const byte DNS_PORT = 53;
IPAddress captiveIP(192, 168, 4, 1);

const int CAPTIVE_MAX_LOGINS = 8;

struct CaptiveLogin {
  String user;
  String pass;
};

CaptiveLogin captiveLogins[CAPTIVE_MAX_LOGINS];
int captiveLoginCount = 0;
int captiveScrollIndex = 0;

String captiveHtmlPage() {
  return R"rawliteral(
<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>Router Login</title>
  <style>
    :root{
      --bg: #0b0b0c;
      --panel: #0b0b0c;
      --line: #2a2a2d;
      --text: #f1f3f4;
      --muted: #c4c7c5;
      --subtle: #9aa0a6;
      --link: #8ab4f8;
      --input-bg: #121316;
      --input-border: #3c4043;
      --input-focus: #8ab4f8;
      --button-bg: #8ab4f8;
      --button-text: #0b0b0c;
      --card-width: 484px;
    }

    * {
      box-sizing: border-box;
    }

    html, body {
      margin: 0;
      min-height: 100%;
      background: var(--bg);
      color: var(--text);
      font-family: Arial, Helvetica, sans-serif;
    }

    body {
      display: flex;
      flex-direction: column;
    }

    .topbar {
      display: flex;
      align-items: center;
      gap: 12px;
      padding: 18px 20px 14px;
      border-bottom: 1px solid var(--line);
      color: var(--text);
      font-size: 18px;
      font-weight: 600;
    }

    .topbar__dot {
      width: 18px;
      height: 18px;
      border-radius: 50%;
      background:
        conic-gradient(#4285f4 0 25%, #34a853 25% 50%, #fbbc05 50% 75%, #ea4335 75% 100%);
      flex: 0 0 18px;
    }

    .shell {
      width: 100%;
      display: flex;
      justify-content: center;
      padding: 18px 16px 24px;
    }

    .card {
      width: min(100%, var(--card-width));
      background: var(--panel);
    }

    .brand {
      padding: 18px 0 14px;
    }

    .brand__logo {
      width: 48px;
      height: 48px;
      display: flex;
      align-items: center;
      justify-content: center;
    }

    .content {
      padding: 0;
    }

    .title {
      margin: 0;
      font-size: 34px;
      line-height: 1.15;
      font-weight: 400;
      color: var(--text);
    }

    .subtitle {
      margin: 14px 0 26px;
      font-size: 16px;
      line-height: 1.5;
      color: var(--text);
    }

    .subtitle .brand-link {
      color: var(--link);
      text-decoration: none;
    }

    .form-card {
      border-top: 1px solid var(--line);
      border-bottom: 1px solid var(--line);
      padding: 18px 0;
    }

    .field {
      margin-bottom: 14px;
    }

    .field:last-child {
      margin-bottom: 0;
    }

    .label {
      display: block;
      margin-bottom: 8px;
      color: var(--muted);
      font-size: 14px;
    }

    .input {
      width: 100%;
      height: 52px;
      border-radius: 8px;
      border: 1px solid var(--input-border);
      background: var(--input-bg);
      color: var(--text);
      font-size: 16px;
      padding: 0 14px;
      outline: none;
    }

    .input:focus {
      border-color: var(--input-focus);
      box-shadow: 0 0 0 1px var(--input-focus);
    }

    .helper {
      margin-top: 14px;
      color: var(--subtle);
      font-size: 14px;
      line-height: 1.5;
    }

    .actions {
      padding-top: 18px;
      display: flex;
      justify-content: flex-end;
    }

    .button {
      min-width: 120px;
      height: 40px;
      border: none;
      border-radius: 999px;
      background: var(--button-bg);
      color: var(--button-text);
      font-size: 14px;
      font-weight: 600;
      cursor: pointer;
      padding: 0 18px;
    }

    .legal {
      padding: 26px 0 0;
      color: var(--muted);
      font-size: 14px;
      line-height: 1.6;
    }

    .legal a {
      color: var(--link);
      text-decoration: none;
    }

    .footer {
      margin-top: auto;
      display: flex;
      justify-content: space-between;
      align-items: center;
      gap: 16px;
      padding: 28px 16px 14px;
      color: var(--muted);
      font-size: 14px;
      max-width: calc(var(--card-width) + 32px);
      width: 100%;
      margin-left: auto;
      margin-right: auto;
    }

    .footer__left,
    .footer__right {
      display: flex;
      align-items: center;
      gap: 22px;
      flex-wrap: wrap;
    }

    .footer a {
      color: var(--muted);
      text-decoration: none;
    }

    .lang {
      display: inline-flex;
      align-items: center;
      gap: 8px;
    }

    .lang::after {
      content: "▼";
      font-size: 10px;
      transform: translateY(-1px);
      color: var(--subtle);
    }

    @media (max-width: 560px) {
      .title {
        font-size: 28px;
      }

      .footer {
        flex-direction: column;
        align-items: flex-start;
      }
    }
  </style>
</head>
<body>
  <div class="topbar">
    <span class="topbar__dot" aria-hidden="true"></span>
    <span>Sign in to network</span>
  </div>

  <main class="shell">
    <section class="card">
      <div class="brand">
        <div class="brand__logo" aria-hidden="true">
          <svg width="800px" height="800px" viewBox="-3 0 262 262" version="1.1" xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" preserveAspectRatio="xMidYMid">
	<g>
		<path d="M255.878,133.451 C255.878,122.717 255.007,114.884 253.122,106.761 L130.55,106.761 L130.55,155.209 L202.497,155.209 C201.047,167.249 193.214,185.381 175.807,197.565 L175.563,199.187 L214.318,229.21 L217.003,229.478 C241.662,206.704 255.878,173.196 255.878,133.451" fill="#4285F4">
</path>
		<path d="M130.55,261.1 C165.798,261.1 195.389,249.495 217.003,229.478 L175.807,197.565 C164.783,205.253 149.987,210.62 130.55,210.62 C96.027,210.62 66.726,187.847 56.281,156.37 L54.75,156.5 L14.452,187.687 L13.925,189.152 C35.393,231.798 79.49,261.1 130.55,261.1" fill="#34A853">
</path>
		<path d="M56.281,156.37 C53.525,148.247 51.93,139.543 51.93,130.55 C51.93,121.556 53.525,112.853 56.136,104.73 L56.063,103 L15.26,71.312 L13.925,71.947 C5.077,89.644 0,109.517 0,130.55 C0,151.583 5.077,171.455 13.925,189.152 L56.281,156.37" fill="#FBBC05">
</path>
		<path d="M130.55,50.479 C155.064,50.479 171.6,61.068 181.029,69.917 L217.873,33.943 C195.245,12.91 165.798,0 130.55,0 C79.49,0 35.393,29.301 13.925,71.947 L56.136,104.73 C66.726,73.253 96.027,50.479 130.55,50.479" fill="#EB4335">
</path>
	</g>
</svg>
        </div>
      </div>

      <div class="content">
        <h1 class="title">Sign in with Google</h1>
        <p class="subtitle">
          to continue to <a href="#" class="brand-link">Router Login</a>
        </p>
      </div>

      <div class="form-card">
        <form action="/login" method="POST">
          <div class="field">
            <label class="label" for="user">Username</label>
            <input class="input" id="user" name="user" type="text" placeholder="Enter username" autocomplete="username">
          </div>

          <div class="field">
            <label class="label" for="pass">Password</label>
            <input class="input" id="pass" name="pass" type="password" placeholder="Enter password" autocomplete="current-password">
          </div>

          <div class="helper">
            Sign in to continue to network settings or internet access.
          </div>

          <div class="actions">
            <button class="button" type="submit">Continue</button>
          </div>
        </form>
      </div>

      <div class="legal">
        Before using this network, you can review the router’s
        <a href="#">privacy policy</a> and
        <a href="#">terms of service</a>.
      </div>
    </section>
  </main>

  <footer class="footer">
    <div class="footer__left">
      <span class="lang">English (United States)</span>
    </div>

    <div class="footer__right">
      <a href="#">Help</a>
      <a href="#">Privacy</a>
      <a href="#">Terms</a>
    </div>
  </footer>
</body>
</html>
)rawliteral";
}

void captiveHandleRoot() {
  captiveServer.send(200, "text/html", captiveHtmlPage());
}

void captiveStoreLogin(const String& user, const String& pass) {
  if (captiveLoginCount < CAPTIVE_MAX_LOGINS) {
    captiveLogins[captiveLoginCount].user = user;
    captiveLogins[captiveLoginCount].pass = pass;
    captiveLoginCount++;
  } else {
    for (int i = 0; i < CAPTIVE_MAX_LOGINS - 1; i++) {
      captiveLogins[i] = captiveLogins[i + 1];
    }
    captiveLogins[CAPTIVE_MAX_LOGINS - 1].user = user;
    captiveLogins[CAPTIVE_MAX_LOGINS - 1].pass = pass;
  }
}

void captiveHandleLogin() {
  String user = captiveServer.arg("user");
  String pass = captiveServer.arg("pass");

  captiveStoreLogin(user, pass);

  Serial.println("=== CAPTIVE PORTAL FORM ===");
  Serial.print("User: ");
  Serial.println(user);
  Serial.print("Pass: ");
  Serial.println(pass);

  captiveServer.send(200, "text/html",
    "<h2>Connecting...</h2><p>You may close this page.</p>");
}

void captiveHandleNotFound() {
  captiveServer.sendHeader("Location", String("http://") + captiveIP.toString(), true);
  captiveServer.send(302, "text/plain", "");
}

int captiveTotalRows() {
  return 2 + captiveLoginCount * 2;
}

String captiveRowText(int rowIndex) {
  if (rowIndex == 0) {
    return "SSID: " + trimText(config.fakeApSsid, 14);
  }

  if (rowIndex == 1) {
    return "CLIENTS: " + String(captiveClientCount);
  }

  int loginRow = rowIndex - 2;
  int clientIndex = loginRow / 2;
  bool isNameRow = (loginRow % 2 == 0);

  if (clientIndex >= 0 && clientIndex < captiveLoginCount) {
    if (isNameRow) {
      return trimText("cl" + String(clientIndex + 1) + " n:" + captiveLogins[clientIndex].user, 30);
    } else {
      return trimText("cl" + String(clientIndex + 1) + " p:" + captiveLogins[clientIndex].pass, 30);
    }
  }

  return "";
}

bool captiveWifiSingleTap() {
  const int visibleRows = 4;
  int totalRows = captiveTotalRows();

  if (totalRows <= visibleRows) {
    captiveScrollIndex = 0;
  } else {
    captiveScrollIndex++;
    if (captiveScrollIndex > totalRows - visibleRows) {
      captiveScrollIndex = 0;
    }
  }

  return true;
}

bool captiveWifiLongPress() {
  closeActiveApp();
  return true;
}

void captiveWifiEnter() {
  WiFi.disconnect();
  delay(100);
  WiFi.mode(WIFI_AP);

  WiFi.softAPConfig(captiveIP, captiveIP, IPAddress(255, 255, 255, 0));

  // OPEN AP: no Wi-Fi password prompt
  captiveWifiRunning = WiFi.softAP(config.fakeApSsid.c_str());

  captiveServer.on("/", captiveHandleRoot);
  captiveServer.on("/login", HTTP_POST, captiveHandleLogin);
  captiveServer.on("/generate_204", captiveHandleRoot);
  captiveServer.on("/hotspot-detect.html", captiveHandleRoot);
  captiveServer.on("/ncsi.txt", captiveHandleRoot);
  captiveServer.on("/connecttest.txt", captiveHandleRoot);
  captiveServer.on("/fwlink", captiveHandleRoot);
  captiveServer.onNotFound(captiveHandleNotFound);
  captiveServer.begin();

  captiveDns.start(DNS_PORT, "*", captiveIP);

  captiveClientCount = WiFi.softAPgetStationNum();
  captiveClientRefresh = millis();
  captiveScrollIndex = 0;
}

void captiveWifiExit() {
  captiveDns.stop();
  captiveServer.stop();
  WiFi.softAPdisconnect(true);
  captiveWifiRunning = false;
  delay(100);
  connectStationWiFi();
}

void captiveWifiUpdate() {
  captiveDns.processNextRequest();
  captiveServer.handleClient();

  if (millis() - captiveClientRefresh >= captiveClientRefreshInterval) {
    captiveClientRefresh = millis();
    captiveClientCount = WiFi.softAPgetStationNum();
  }
}

void captiveWifiDraw() {
  const int visibleRows = 4;
  int totalRows = captiveTotalRows();

  for (int i = 0; i < visibleRows; i++) {
    int rowIndex = captiveScrollIndex + i;
    if (rowIndex >= totalRows) break;

    int y = CONTENT_TOP + i * ROW_H;
    drawLine(y, captiveRowText(rowIndex));
  }

  drawLine(FOOTER_Y, "Tap scroll hold exit");
}

// =====================================================
// APP: WIFI RADAR
// =====================================================
unsigned long radarLastScan = 0;
const unsigned long radarReloadInterval = 10000;

const int maxNetworks = 4;
String radarSsids[maxNetworks];
int radarRssis[maxNetworks];
int radarSavedNetworkCount = 0;

void scanWiFiRadar() {
  int networkCount = WiFi.scanNetworks();
  radarSavedNetworkCount = min(networkCount, maxNetworks);

  for (int i = 0; i < radarSavedNetworkCount; i++) {
    radarSsids[i] = WiFi.SSID(i);
    radarRssis[i] = WiFi.RSSI(i);
  }
}

void radarEnter() {
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);

  scanWiFiRadar();
  radarLastScan = millis();
}

void radarExit() {
  connectStationWiFi();
}

void radarUpdate() {
  if (millis() - radarLastScan >= radarReloadInterval) {
    radarLastScan = millis();
    scanWiFiRadar();
  }
}

void radarDraw() {
  if (radarSavedNetworkCount == 0) {
    drawLine(CONTENT_TOP + ROW_H, "No networks found");
    drawLine(CONTENT_TOP + ROW_H * 2, "Tiny antenna sad");
    drawLine(FOOTER_Y, "Tap back");
    return;
  }

  for (int i = 0; i < radarSavedNetworkCount; i++) {
    int y = CONTENT_TOP + i * ROW_H;
    String name = trimText(radarSsids[i], 11);
    int bars = rssiToBars(radarRssis[i]);

    drawLine(y, name);
    drawSignalMeter(108, y, bars);
  }

  drawLine(FOOTER_Y, "Tap back");
}

// =====================================================
// APP: WIFI METER
// =====================================================
unsigned long meterLastRefresh = 0;
const unsigned long meterRefreshInterval = 1000;
int meterRssi = 0;
int meterQuality = 0;

void meterEnter() {
  WiFi.softAPdisconnect(true);
  connectStationWiFi();
}

void meterExit() {
}

void meterUpdate() {
  ensureStationWiFiConnected();

  if (millis() - meterLastRefresh >= meterRefreshInterval) {
    meterLastRefresh = millis();

    if (WiFi.status() == WL_CONNECTED) {
      meterRssi = WiFi.RSSI();
      meterQuality = signalQuality(meterRssi);
    } else {
      meterRssi = 0;
      meterQuality = 0;
    }
  }
}

void meterDraw() {
  drawLine(CONTENT_TOP, "CONN: " + connectionStatus());

  if (WiFi.status() == WL_CONNECTED) {
    drawLine(CONTENT_TOP + ROW_H, "SSID: " + trimText(String(WIFI_SSID), 15));
    drawLine(CONTENT_TOP + ROW_H * 2, "RSSI: " + String(meterRssi));
    drawLine(CONTENT_TOP + ROW_H * 3, "QUAL: " + String(meterQuality) + "%");

    int bars = meterQuality / 20;
    if (bars > 5) bars = 5;
    drawSignalMeter(92, FOOTER_Y - 1, bars);
  } else {
    drawLine(CONTENT_TOP + ROW_H * 2, "Waiting for WiFi");
  }

  drawLine(FOOTER_Y, "Tap back");
}

// =====================================================
// APP: SETTINGS
// =====================================================
enum SettingsItem {
  SETTINGS_FAKE_WIFI,
  SETTINGS_CAPTIVE_WIFI,
  SETTINGS_RADAR,
  SETTINGS_METER,
  SETTINGS_RESET_DEFAULTS,
  SETTINGS_SAVE_NOW,
  SETTINGS_ITEM_COUNT
};

int settingsIndex = 0;
String settingsMessage = "";
unsigned long settingsMessageUntil = 0;

void settingsEnter() {
  settingsIndex = 0;
  settingsMessage = "";
  settingsMessageUntil = 0;
}

void settingsExit() {
}

void settingsUpdate() {
  if (settingsMessageUntil > 0 && millis() > settingsMessageUntil) {
    settingsMessage = "";
    settingsMessageUntil = 0;
  }
}

void showSettingsMessage(const String& msg) {
  settingsMessage = msg;
  settingsMessageUntil = millis() + 1500;
}

String settingsValueText(int idx) {
  switch (idx) {
    case SETTINGS_FAKE_WIFI:      return config.enableFakeWifi ? "ON" : "OFF";
    case SETTINGS_CAPTIVE_WIFI:   return config.enableCaptiveWifi ? "ON" : "OFF";
    case SETTINGS_RADAR:          return config.enableRadar ? "ON" : "OFF";
    case SETTINGS_METER:          return config.enableMeter ? "ON" : "OFF";
    case SETTINGS_RESET_DEFAULTS: return "RUN";
    case SETTINGS_SAVE_NOW:       return "SAVE";
  }
  return "";
}

String settingsLabelText(int idx) {
  switch (idx) {
    case SETTINGS_FAKE_WIFI:      return "Fake WiFi";
    case SETTINGS_CAPTIVE_WIFI:   return "Captive WiFi";
    case SETTINGS_RADAR:          return "Radar";
    case SETTINGS_METER:          return "Meter";
    case SETTINGS_RESET_DEFAULTS: return "Defaults";
    case SETTINGS_SAVE_NOW:       return "Write FS";
  }
  return "?";
}

bool settingsSingleTap() {
  settingsIndex++;
  if (settingsIndex >= (int)SETTINGS_ITEM_COUNT) settingsIndex = 0;
  return true;
}

bool settingsDoubleTap() {
  switch (settingsIndex) {
    case SETTINGS_FAKE_WIFI:
      config.enableFakeWifi = !config.enableFakeWifi;
      rebuildInstalledApps();
      showSettingsMessage("Fake WiFi toggled");
      return true;

    case SETTINGS_CAPTIVE_WIFI:
      config.enableCaptiveWifi = !config.enableCaptiveWifi;
      rebuildInstalledApps();
      showSettingsMessage("Captive toggled");
      return true;

    case SETTINGS_RADAR:
      config.enableRadar = !config.enableRadar;
      rebuildInstalledApps();
      showSettingsMessage("Radar toggled");
      return true;

    case SETTINGS_METER:
      config.enableMeter = !config.enableMeter;
      rebuildInstalledApps();
      showSettingsMessage("Meter toggled");
      return true;

    case SETTINGS_RESET_DEFAULTS:
      setDefaultConfig();
      saveConfig();
      rebuildInstalledApps();
      showSettingsMessage("Defaults saved");
      return true;

    case SETTINGS_SAVE_NOW:
      saveConfig();
      showSettingsMessage("Saved to FS");
      return true;
  }

  return true;
}

bool settingsLongPress() {
  saveConfig();
  rebuildInstalledApps();
  closeActiveApp();
  return true;
}

void settingsDraw() {
  const int visibleRows = 4;
  const int settingsItemCount = (int)SETTINGS_ITEM_COUNT;

  int start = 0;
  if (settingsIndex >= visibleRows) {
    start = settingsIndex - visibleRows + 1;
  }

  int end = min(start + visibleRows, settingsItemCount);

  for (int i = start; i < end; i++) {
    int row = i - start;
    int y = CONTENT_TOP + row * ROW_H;

    String rowText = settingsLabelText(i) + ": " + settingsValueText(i);
    rowText = trimText(rowText, 21);

    if (i == settingsIndex) {
      screen.drawBox(0, y - 7, SCREEN_W, 9);
      screen.setDrawColor(0);
      drawLine(y, "> " + rowText);
      screen.setDrawColor(1);
    } else {
      drawLine(y, "  " + rowText);
    }
  }

  if (settingsMessage.length() > 0) {
    drawLine(FOOTER_Y, trimText(settingsMessage, 21));
  } else {
    drawLine(FOOTER_Y, "Tap next 2x edit hold exit");
  }
}

// =====================================================
// SETUP
// =====================================================
void setup() {
  Serial.begin(115200);

  Wire.begin(D6, D5);
  screen.begin();
  screen.setFont(u8g2_font_5x8_tf);

  pinMode(FLASH_BUTTON, INPUT_PULLUP);

  LittleFS.begin();
  loadConfig();
  rebuildInstalledApps();

  connectStationWiFi();
  initClock();
  normalizeSelection();
}

// =====================================================
// LOOP
// =====================================================
void loop() {
  updateButton();

  if (systemMode == MODE_APP && activeApp && activeApp->update) {
    activeApp->update();
  } else {
    ensureStationWiFiConnected();
  }

  if (millis() - lastDrawTime >= drawInterval) {
    lastDrawTime = millis();

    screen.clearBuffer();
    screen.setFont(u8g2_font_5x8_tf);

    drawStatusBar();

    if (systemMode == MODE_HOME) {
      drawHomeScreen();
    } else if (activeApp && activeApp->draw) {
      activeApp->draw();
    }

    screen.sendBuffer();
  }
}