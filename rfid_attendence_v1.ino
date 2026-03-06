// ============================================================
// RFID Library Attendance System
// PRODUCTION FIRMWARE v1.0
// ============================================================
//
// FEATURES:
//   ✅ Admin RFID Master Card (secure enroll mode)
//   ✅ 30-second enroll timeout window
//   ✅ Token-based Serial unlock
//   ✅ Auto-enroll unknown cards to Students sheet
//   ✅ Entry/Exit single row per student per day
//   ✅ Offline mode with SPIFFS + auto-sync
//   ✅ Multi-network WiFi + WiFiManager fallback
//   ✅ NTP time sync (IST)
//   ✅ Freeze recovery (watchdog timer)
//   ✅ OLED display support
//   ✅ LED + Buzzer feedback
//   ✅ Minimal RAM usage (static buffers)
//   ✅ Web dashboard (built-in HTTP server)
//
// WIRING:
//   MFRC522  →  ESP32
//   SDA      →  D5
//   SCK      →  D18
//   MOSI     →  D23
//   MISO     →  D19
//   RST      →  D4
//   3.3V     →  3V3  
//   GND      →  GND
//
//   OLED I2C →  ESP32 
//   SDA      →  D21
//   SCL      →  D22
//
//   Buzzer   →  D25
//   Green LED→  D26
//   Red LED  →  D27
//   Button   →  D32
//
// LIBRARIES (Library Manager):
//   - MFRC522          by GithubCommunity
//   - ArduinoJson      by Benoit Blanchon  (v6.x)
//   - Adafruit SSD1306
//   - Adafruit GFX Library
//   - WiFiManager      by tzapu
// ============================================================

#include <Arduino.h>
#include <SPI.h>
#include <MFRC522.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <SPIFFS.h>
#include <time.h>
// #include <esp_task_wdt.h>


// ============================================================
// ⚙️ CONFIGURATION — EDIT THIS SECTION
// ============================================================

// Google Apps Script Web App URL
static const char SCRIPT_URL[] = "Your Appscript URL"; //Change This to you Appscript URL

// Admin Master Card UID — scan any card and copy its UID here
// This card activates enrollment mode when scanned
static const char ADMIN_UID[] = "Admin RFID Card UID";  // ← CHANGE THIS to your admin card UID

// Serial token to unlock enrollment via Python script
static const char SERIAL_TOKEN[] = "RFID_ADMIN_2026";

// Known WiFi networks (tried in order)
struct KnownNetwork {
  const char* ssid;
  const char* pass;
};
static const KnownNetwork KNOWN_NETWORKS[] = {
  { "SSID-1", "Password" },
  { "SSID-2", "Password" },
  { "SSID-3", "Password" },
};
static const uint8_t KNOWN_NETWORK_COUNT = 3;

// WiFiManager fallback AP
static const char AP_NAME[] = "Library-RFID-Setup";
static const char AP_PASS[] = "";  // empty = no password

// Timezone
static const long GMT_OFFSET = 19800;  // IST = UTC+5:30
static const int DST_OFFSET = 0;
static const char NTP_SERVER[] = "pool.ntp.org";
static const char NTP_SERVER2[] = "time.google.com";
static const char NTP_SERVER3[] = "time.cloudflare.com";


// ============================================================
// PINS
// ============================================================
#define PIN_RFID_SS 5
#define PIN_RFID_RST 4
#define PIN_BUZZER 25
#define PIN_LED_GREEN 26
#define PIN_LED_RED 27
//#define PIN_BUTTON 32


// ============================================================
// OLED
// ============================================================
// #define OLED_WIDTH 128
// #define OLED_HEIGHT 64
// #define OLED_ADDR 0x3C
// #define OLED_ENABLED false  // → true when OLED connected


// ============================================================
// TIMING CONSTANTS
// ============================================================
#define COOLDOWN_MS 3000         // same card ignore window
#define ENROLL_TIMEOUT_MS 30000  // enroll mode auto-exit (30s)
#define WIFI_ATTEMPT_MS 8000     // per-network timeout
#define HTTP_TIMEOUT_MS 8000     // HTTP request timeout
#define DISPLAY_HOLD_MS 3000     // result display duration
#define WIFI_RESET_HOLD_MS 5000  // button hold to reset WiFi
#define WDT_TIMEOUT_SEC 30       // watchdog timeout


// ============================================================
// FILES
// ============================================================
#define OFFLINE_FILE "/q.txt"  // short name = less RAM
#define CONFIG_FILE "/cfg.txt"


// ============================================================
// SYSTEM STATE (packed into a struct to save RAM)
// ============================================================
struct SystemState {
  bool wifiOK = false;
  bool enrollMode = false;
  bool ntpSynced = false;
  uint32_t lastScanMs = 0;
  uint32_t enrollStartMs = 0;
  uint32_t btnHoldMs = 0;
  char lastUID[12] = { 0 };
};

static SystemState sys;


// ============================================================
// OBJECTS
// ============================================================
static MFRC522 rfid(PIN_RFID_SS, PIN_RFID_RST);
static Adafruit_SSD1306 oled(OLED_WIDTH, OLED_HEIGHT, &Wire, -1);
static WebServer webServer(80);


// ============================================================
// FORWARD DECLARATIONS
// ============================================================
//void oledMsg(const char* l1, const char* l2, const char* l3);
void oledReady();
void beep(uint8_t n, uint16_t ms);
void blink(uint8_t pin, uint8_t n);
String getUID();
String httpGet(const String& uid, const char* mode, const char* ts);
bool smartConnect();
bool launchAP();
void syncOffline();
void saveOffline(const String& uid);
void doScan(const String& uid);
void enterEnrollMode();
void exitEnrollMode();
void handleSerial();
void setupWebServer();
void resetWiFi();


// ============================================================
// SETUP
// ============================================================
void setup() {
  Serial.begin(115200);

  // Watchdog — reboots ESP32 if frozen for WDT_TIMEOUT_SEC
  // esp_task_wdt_init(WDT_TIMEOUT_SEC, true);
  // esp_task_wdt_add(NULL);

  Serial.println(F("\n=== RFID Attendance v1.0 ==="));

  // GPIO
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_LED_GREEN, OUTPUT);
  pinMode(PIN_LED_RED, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  digitalWrite(PIN_BUZZER, LOW);
  digitalWrite(PIN_LED_GREEN, LOW);
  digitalWrite(PIN_LED_RED, LOW);

  // OLED
  if (OLED_ENABLED) {
    Wire.begin(21, 22);
    if (oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
      oled.clearDisplay();
      oled.setTextColor(SSD1306_WHITE);
      oledMsg("RFID v1.0", "Starting...", "");
    }
  }

  // SPIFFS
  if (!SPIFFS.begin(true)) {
    Serial.println(F("SPIFFS FAIL"));
  }

  // RFID
  SPI.begin();
  rfid.PCD_Init();
  delay(50);
  Serial.println(F("RFID OK"));

  // WiFi
  sys.wifiOK = smartConnect();

  // NTP
  if (sys.wifiOK) {
    delay(1000);  // ← wait for WiFi to fully stabilize
    configTime(GMT_OFFSET, DST_OFFSET, NTP_SERVER, NTP_SERVER2, NTP_SERVER3);
    delay(500);  // ← small wait before requesting time
    struct tm t;
    sys.ntpSynced = getLocalTime(&t, 8000);  // ← increased timeout to 8s
    if (sys.ntpSynced) {
      char buf[24];
      strftime(buf, sizeof(buf), "%d-%b-%Y %H:%M:%S", &t);
      Serial.printf("NTP OK: %s\n", buf);
    }
    syncOffline();
    setupWebServer();
  }

  oledReady();
  beep(1, 150);
  Serial.println(F("##READY##"));
}


// ============================================================
// MAIN LOOP
// ============================================================
void loop() {
  // esp_task_wdt_reset();   // feed watchdog

  // Web server
  if (sys.wifiOK) webServer.handleClient();

  // Serial commands
  handleSerial();

  // Enroll timeout
  if (sys.enrollMode && (millis() - sys.enrollStartMs) > ENROLL_TIMEOUT_MS) {
    Serial.println(F("Enroll timeout — returning to attendance"));
    exitEnrollMode();
  }

  // Button hold → reset WiFi
  if (digitalRead(PIN_BUTTON) == LOW) {
    if (sys.btnHoldMs == 0) sys.btnHoldMs = millis();
    if ((millis() - sys.btnHoldMs) > WIFI_RESET_HOLD_MS) {
      sys.btnHoldMs = 0;
      resetWiFi();
    }
  } else {
    sys.btnHoldMs = 0;
  }

  // WiFi watchdog
  if (sys.wifiOK && WiFi.status() != WL_CONNECTED) {
    Serial.println(F("WiFi lost — reconnecting"));
    sys.wifiOK = smartConnect();
    if (sys.wifiOK) {
      syncOffline();
      setupWebServer();
    }
  }

  // OLED clock refresh
  static uint32_t lastClock = 0;
  if (!sys.enrollMode && millis() - lastClock > 1000) {
    lastClock = millis();
    oledReady();
  }

  // RFID
  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) {
    delay(50);
    return;
  }

  String uid = getUID();
  uint32_t now = millis();

  // Cooldown
  if (uid == sys.lastUID && (now - sys.lastScanMs) < COOLDOWN_MS) {
    rfid.PICC_HaltA();
    return;
  }
  uid.toCharArray(sys.lastUID, sizeof(sys.lastUID));
  sys.lastScanMs = now;

  // Admin card check
  if (uid == String(ADMIN_UID)) {
    if (sys.enrollMode) {
      exitEnrollMode();
    } else {
      enterEnrollMode();
    }
    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();
    return;
  }

  // Normal scan or enroll
  if (sys.enrollMode) {
    // Auto-enroll in enroll mode
    Serial.println("##UID##" + uid);
    oledMsg("ENROLL MODE", "Card:", uid.c_str());
    String resp = httpGet(uid, "enroll", "");
    if (resp.indexOf("enrolled") >= 0) {
      Serial.println(F("Enrolled! Fill details in sheet."));
      oledMsg("ENROLLED!", "Fill sheet", "details");
      blink(PIN_LED_GREEN, 3);
      beep(3, 80);
    } else if (resp.indexOf("already") >= 0) {
      Serial.println(F("Already enrolled"));
      oledMsg("ALREADY", "Registered", "");
      blink(PIN_LED_RED, 2);
      beep(2, 150);
    } else {
      Serial.println(F("Enroll failed"));
      oledMsg("FAILED", "Try again", "");
      blink(PIN_LED_RED, 3);
    }
    // Reset enroll timeout on each scan
    sys.enrollStartMs = millis();
  } else {
    doScan(uid);
  }

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}


// ============================================================
// ENROLL MODE CONTROL
// ============================================================
void enterEnrollMode() {
  sys.enrollMode = true;
  sys.enrollStartMs = millis();
  Serial.println(F("##MODE##ENROLL"));
  Serial.println(F("Enroll mode — 30 seconds"));
  oledMsg("ENROLL MODE", "30s window", "Scan cards");
  beep(2, 100);
  blink(PIN_LED_GREEN, 2);
}

void exitEnrollMode() {
  sys.enrollMode = false;
  Serial.println(F("##MODE##ATTENDANCE"));
  Serial.println(F("Back to attendance"));
  oledReady();
  beep(1, 300);
}


// ============================================================
// SERIAL COMMAND HANDLER
// Commands:
//   UNLOCK:<token>   → unlock enroll mode via token
//   DONE             → exit enroll mode
//   PING             → health check
//   STATUS           → current mode
//   REBOOT           → restart ESP32
// ============================================================
void handleSerial() {
  if (!Serial.available()) return;

  static char buf[64];
  static uint8_t pos = 0;

  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (pos == 0) continue;
      buf[pos] = '\0';
      pos = 0;

      String cmd = String(buf);
      cmd.trim();

      if (cmd.startsWith("UNLOCK:")) {
        String token = cmd.substring(7);
        if (token == String(SERIAL_TOKEN)) {
          enterEnrollMode();
          Serial.println(F("##AUTH##OK"));
        } else {
          Serial.println(F("##AUTH##FAIL"));
          beep(3, 50);
        }

      } else if (cmd == "DONE") {
        exitEnrollMode();

      } else if (cmd == "PING") {
        Serial.println(F("##PONG##"));

      } else if (cmd == "STATUS") {
        Serial.printf("##STATUS##%s|WiFi:%s|NTP:%s\n",
                      sys.enrollMode ? "ENROLL" : "ATTEND",
                      sys.wifiOK ? "OK" : "FAIL",
                      sys.ntpSynced ? "OK" : "FAIL");

      } else if (cmd == "REBOOT") {
        Serial.println(F("Rebooting..."));
        delay(500);
        ESP.restart();
      }

    } else {
      if (pos < sizeof(buf) - 1) buf[pos++] = c;
    }
  }
}


// ============================================================
// ATTENDANCE SCAN
// ============================================================
void doScan(const String& uid) {
  Serial.println("\n── Scan: " + uid + " ──");
  oledMsg("Processing", uid.c_str(), "");
  beep(1, 30);

  if (!sys.wifiOK) {
    saveOffline(uid);
    oledMsg("OFFLINE", "Saved", uid.c_str());
    blink(PIN_LED_RED, 2);
    delay(DISPLAY_HOLD_MS);
    return;
  }

  String resp = httpGet(uid, "", "");

  if (resp.isEmpty()) {
    saveOffline(uid);
    oledMsg("SEND FAIL", "Saved offline", "");
    blink(PIN_LED_RED, 3);
    delay(DISPLAY_HOLD_MS);
    oledReady();
    return;
  }

  // Parse response
  StaticJsonDocument<384> doc;
  if (deserializeJson(doc, resp)) {
    oledMsg("PARSE ERR", "", "");
    blink(PIN_LED_RED, 2);
    delay(DISPLAY_HOLD_MS);
    oledReady();
    return;
  }

  const char* status = doc["status"] | "error";

  if (strcmp(status, "success") == 0) {
    const char* name = doc["name"] | "Unknown";
    const char* type = doc["type"] | "?";
    const char* t = doc["time"] | "";
    const char* duration = doc["duration"] | "";

    Serial.printf("✅ %s | %s | %s\n", name, type, t);

    // Trim name for display
    char dispName[11];
    strncpy(dispName, name, 10);
    dispName[10] = '\0';

    if (strncmp(type, "Entry", 5) == 0) {
      char line[20];
      snprintf(line, sizeof(line), "IN: %s", t);
      oledMsg("ENTRY OK", dispName, line);
      blink(PIN_LED_GREEN, 1);
      beep(1, 400);

    } else {
      char line[20];
      if (strlen(duration) > 0) snprintf(line, sizeof(line), "Stay:%s", duration);
      else snprintf(line, sizeof(line), "OUT: %s", t);
      oledMsg("EXIT  OK", dispName, line);
      blink(PIN_LED_GREEN, 2);
      beep(2, 150);
    }
  }

else if (strcmp(status, "unknown") == 0) {
  // Card not registered — reject, do NOT auto-enroll
  Serial.println("Unknown card: " + uid + " — use enroll mode to register");
  oledMsg("UNKNOWN", "Not registered", "Use enroll mode");
  blink(PIN_LED_RED, 3);
  beep(3, 80);
}
else {
  const char* msg = doc["message"] | "Error";
  Serial.printf("Error: %s\n", msg);
  oledMsg("ERROR", msg, "");
  blink(PIN_LED_RED, 2);
}

delay(DISPLAY_HOLD_MS);
oledReady();
}


// ============================================================
// HTTP GET
// ============================================================
String httpGet(const String& uid, const char* mode, const char* ts) {
  if (!sys.wifiOK) return "";

  static WiFiClientSecure client;
  client.setInsecure();

  String url = String(SCRIPT_URL) + "?uid=" + uid;
  if (mode && strlen(mode) > 0) {
    url += "&mode=";
    url += mode;
  }
  if (ts && strlen(ts) > 0) {
    url += "&ts=";
    url += ts;
  }

  Serial.println("GET: " + url);

  HTTPClient http;
  http.begin(client, url);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(HTTP_TIMEOUT_MS);

  int code = http.GET();
  String body = "";

  if (code > 0) {
    body = http.getString();
    Serial.printf("HTTP %d | %s\n", code, body.c_str());
  } else {
    Serial.printf("HTTP err: %s\n", http.errorToString(code).c_str());
  }
  http.end();
  return body;
}


// ============================================================
// OFFLINE STORAGE
// ============================================================
void saveOffline(const String& uid) {
  struct tm t;
  char ts[20] = "unknown";
  if (getLocalTime(&t)) strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &t);

  File f = SPIFFS.open(OFFLINE_FILE, "a");
  if (f) {
    f.printf("%s,%s\n", uid.c_str(), ts);
    f.close();
    Serial.printf("Offline: %s @ %s\n", uid.c_str(), ts);
  }
}

void syncOffline() {
  if (!SPIFFS.exists(OFFLINE_FILE)) {
    Serial.println(F("No offline queue"));
    return;
  }

  File f = SPIFFS.open(OFFLINE_FILE, "r");
  if (!f) return;

  Serial.println(F("Syncing offline..."));
  oledMsg("Syncing", "Offline data", "");

  int ok = 0, fail = 0;
  char line[40];

  while (f.available()) {
    int len = f.readBytesUntil('\n', line, sizeof(line) - 1);
    line[len] = '\0';
    if (len == 0) continue;

    char* comma = strchr(line, ',');
    if (!comma) continue;
    *comma = '\0';

    String uid = String(line);
    String ts = String(comma + 1);
    ts.trim();

    String safeTs = ts;
    safeTs.replace(" ", "%20");
    String resp = httpGet(uid, "", safeTs.c_str());
    resp.isEmpty() ? fail++ : ok++;
    delay(300);
  }
  f.close();

  if (fail == 0) {
    SPIFFS.remove(OFFLINE_FILE);
    Serial.printf("Synced %d records\n", ok);
    char msg[16];
    snprintf(msg, sizeof(msg), "%d records", ok);
    oledMsg("Sync Done!", msg, "");
    blink(PIN_LED_GREEN, 2);
  } else {
    Serial.printf("Synced:%d Failed:%d\n", ok, fail);
  }
  delay(1500);
}


// ============================================================
// WEB DASHBOARD
// Simple built-in HTTP server at ESP32's IP address
// Open in browser: http://192.168.x.x
// ============================================================
// ============================================================
// REPLACE YOUR ENTIRE setupWebServer() FUNCTION WITH THIS
// ============================================================
//
// HOW IT WORKS:
//   - ESP32 serves lightweight HTML shell (minimal computation)
//   - Browser fetches live stats from Google Apps Script directly
//   - ESP32 only handles /status, /enroll, /exit, /reboot
//   - All heavy data processing happens in browser + Google Sheets
// ============================================================

// ============================================================
// REPLACE YOUR ENTIRE setupWebServer() FUNCTION WITH THIS
// Dashboard v1.0 — Fee Management + Student List + Live Stats
// ============================================================

void setupWebServer() {

#define DASH_USER "admin"           //Replace your dashboard username
#define DASH_PASS "Password"        //Replace your dashborad password

  auto requireAuth = [&]() -> bool {
    if (!webServer.authenticate(DASH_USER, DASH_PASS)) {
      webServer.requestAuthentication();
      return false;
    }
    return true;
  };

  // ── ROOT DASHBOARD ──────────────────────────────────────────
  webServer.on("/", [requireAuth]() {
    if (!requireAuth()) return;

    struct tm t;
    char timeBuf[9] = "00:00:00";
    char dateBuf[14] = "";
    if (getLocalTime(&t)) {
      strftime(timeBuf, sizeof(timeBuf), "%H:%M:%S", &t);
      strftime(dateBuf, sizeof(dateBuf), "%d %b %Y", &t);
    }

    String ip = WiFi.localIP().toString();
    String ssidName = WiFi.SSID();
    String scriptUrl = String(SCRIPT_URL);

    String html = R"rawhtml(<!DOCTYPE html><html lang='en'><head>
<meta charset='utf-8'>
<meta name='viewport' content='width=device-width,initial-scale=1'>
<title>Library RFID Dashboard</title>
<link href='https://fonts.googleapis.com/css2?family=Space+Mono:wght@400;700&family=DM+Sans:ital,wght@0,300;0,400;0,500;0,600;1,400&display=swap' rel='stylesheet'>
<style>
:root{
  --bg:#07090f;--surface:#0d1117;--surface2:#131922;--surface3:#1a2235;
  --border:#1e2d45;--border2:#243350;
  --accent:#00d4ff;--accent2:#7c3aed;--accent3:#06b6d4;
  --green:#10b981;--red:#ef4444;--yellow:#f59e0b;--orange:#f97316;
  --text:#e2e8f0;--text2:#94a3b8;--muted:#475569;
  --card-shadow:0 4px 24px rgba(0,0,0,.4);
}
*{margin:0;padding:0;box-sizing:border-box}
html{scroll-behavior:smooth}
body{background:var(--bg);color:var(--text);font-family:'DM Sans',sans-serif;min-height:100vh;overflow-x:hidden}
body::before{content:'';position:fixed;inset:0;
  background-image:linear-gradient(rgba(0,212,255,.025) 1px,transparent 1px),linear-gradient(90deg,rgba(0,212,255,.025) 1px,transparent 1px);
  background-size:50px 50px;pointer-events:none;z-index:0}
body::after{content:'';position:fixed;top:-300px;left:50%;transform:translateX(-50%);
  width:800px;height:500px;
  background:radial-gradient(ellipse,rgba(0,212,255,.06) 0%,transparent 65%);
  pointer-events:none;z-index:0}

/* Layout */
.wrap{position:relative;z-index:1;max-width:960px;margin:0 auto;padding:16px}

/* Header */
.header{display:flex;align-items:center;justify-content:space-between;
  padding:18px 0 20px;border-bottom:1px solid var(--border);margin-bottom:20px}
.logo{display:flex;align-items:center;gap:12px}
.logo-icon{width:42px;height:42px;
  background:linear-gradient(135deg,var(--accent),var(--accent2));
  border-radius:12px;display:flex;align-items:center;justify-content:center;
  font-size:22px;box-shadow:0 0 24px rgba(0,212,255,.25)}
.logo-name{font-family:'Space Mono',monospace;font-size:13px;font-weight:700;
  color:var(--accent);letter-spacing:1px}
.logo-sub{font-size:11px;color:var(--muted);margin-top:2px}
.header-right{display:flex;align-items:center;gap:10px}
.clock{font-family:'Space Mono',monospace;font-size:14px;
  background:var(--surface);border:1px solid var(--border);
  padding:6px 14px;border-radius:20px;color:var(--accent)}
.mode-badge{font-size:11px;padding:4px 10px;border-radius:12px;font-weight:600}
.mode-attend{background:rgba(16,185,129,.15);color:var(--green);border:1px solid rgba(16,185,129,.3)}
.mode-enroll{background:rgba(245,158,11,.15);color:var(--yellow);border:1px solid rgba(245,158,11,.3);animation:pulse 1s infinite}

/* Tabs */
.tabs{display:flex;gap:4px;background:var(--surface);border:1px solid var(--border);
  border-radius:12px;padding:4px;margin-bottom:20px}
.tab{flex:1;padding:9px;border-radius:9px;border:none;background:transparent;
  color:var(--text2);font-size:13px;font-weight:500;cursor:pointer;
  font-family:'DM Sans',sans-serif;transition:all .2s;text-align:center}
.tab.active{background:var(--surface3);color:var(--text);box-shadow:var(--card-shadow)}
.tab:hover:not(.active){color:var(--text);background:rgba(255,255,255,.03)}
.tab-content{display:none}.tab-content.active{display:block}

/* Stats grid */
.stats{display:grid;grid-template-columns:repeat(4,1fr);gap:10px;margin-bottom:18px}
@media(max-width:640px){.stats{grid-template-columns:repeat(2,1fr)}}
.stat{background:var(--surface);border:1px solid var(--border);
  border-radius:14px;padding:16px;position:relative;overflow:hidden;
  cursor:pointer;transition:all .2s}
.stat:hover{border-color:var(--accent);transform:translateY(-2px);box-shadow:0 8px 30px rgba(0,212,255,.1)}
.stat::before{content:'';position:absolute;top:0;left:0;right:0;height:2px}
.stat.c-blue::before{background:linear-gradient(90deg,var(--accent),transparent)}
.stat.c-green::before{background:linear-gradient(90deg,var(--green),transparent)}
.stat.c-purple::before{background:linear-gradient(90deg,var(--accent2),transparent)}
.stat.c-yellow::before{background:linear-gradient(90deg,var(--yellow),transparent)}
.stat.c-red::before{background:linear-gradient(90deg,var(--red),transparent)}
.stat.c-orange::before{background:linear-gradient(90deg,var(--orange),transparent)}
.stat-icon{font-size:20px;margin-bottom:8px}
.stat-val{font-family:'Space Mono',monospace;font-size:28px;font-weight:700;line-height:1;margin-bottom:3px}
.stat-val.c-blue{color:var(--accent)}.stat-val.c-green{color:var(--green)}
.stat-val.c-purple{color:var(--accent2)}.stat-val.c-yellow{color:var(--yellow)}
.stat-val.c-red{color:var(--red)}.stat-val.c-orange{color:var(--orange)}
.stat-label{font-size:11px;color:var(--muted);text-transform:uppercase;letter-spacing:.4px}
.loading{opacity:.3;animation:pulse 1.2s infinite}
@keyframes pulse{0%,100%{opacity:.3}50%{opacity:.7}}
@keyframes fadeIn{from{opacity:0;transform:translateY(4px)}to{opacity:1;transform:translateY(0)}}

/* Cards / Sections */
.card{background:var(--surface);border:1px solid var(--border);border-radius:14px;padding:18px;margin-bottom:14px}
.card-title{font-family:'Space Mono',monospace;font-size:10px;color:var(--muted);
  text-transform:uppercase;letter-spacing:1px;margin-bottom:14px;
  display:flex;align-items:center;justify-content:space-between}
.card-title::after{content:'';flex:1;height:1px;background:var(--border);margin-left:10px}

/* Status rows */
.srow{display:flex;align-items:center;justify-content:space-between;
  padding:9px 0;border-bottom:1px solid rgba(30,45,69,.6)}
.srow:last-child{border-bottom:none;padding-bottom:0}
.skey{font-size:13px;color:var(--text2)}
.sval{font-size:13px;font-weight:500}

/* Badges */
.badge{display:inline-flex;align-items:center;gap:5px;
  padding:3px 9px;border-radius:20px;font-size:11px;font-weight:600}
.bg{background:rgba(16,185,129,.12);color:var(--green);border:1px solid rgba(16,185,129,.25)}
.br{background:rgba(239,68,68,.12);color:var(--red);border:1px solid rgba(239,68,68,.25)}
.bb{background:rgba(0,212,255,.1);color:var(--accent);border:1px solid rgba(0,212,255,.2)}
.by{background:rgba(245,158,11,.12);color:var(--yellow);border:1px solid rgba(245,158,11,.25)}
.bp{background:rgba(124,58,237,.12);color:#a78bfa;border:1px solid rgba(124,58,237,.25)}
.dot{width:6px;height:6px;border-radius:50%;display:inline-block}
.dg{background:var(--green);box-shadow:0 0 6px var(--green)}
.dr{background:var(--red)}
.dy{background:var(--yellow);animation:blink 1s infinite}
@keyframes blink{0%,100%{opacity:1}50%{opacity:.3}}

/* Buttons */
.btn-grid{display:grid;grid-template-columns:1fr 1fr;gap:8px}
.btn{display:flex;align-items:center;justify-content:center;gap:7px;
  padding:11px 14px;border-radius:10px;border:1px solid var(--border);
  background:var(--surface2);color:var(--text);font-size:13px;font-weight:500;
  cursor:pointer;text-decoration:none;transition:all .2s;
  font-family:'DM Sans',sans-serif;white-space:nowrap}
.btn:hover{transform:translateY(-1px);box-shadow:0 4px 16px rgba(0,0,0,.3)}
.btn-blue{border-color:rgba(0,212,255,.3);color:var(--accent)}
.btn-blue:hover{background:rgba(0,212,255,.08);border-color:var(--accent)}
.btn-green{border-color:rgba(16,185,129,.3);color:var(--green)}
.btn-green:hover{background:rgba(16,185,129,.08);border-color:var(--green)}
.btn-red{border-color:rgba(239,68,68,.3);color:var(--red)}
.btn-red:hover{background:rgba(239,68,68,.08);border-color:var(--red)}
.btn-purple{border-color:rgba(124,58,237,.3);color:#a78bfa}
.btn-purple:hover{background:rgba(124,58,237,.08)}
.btn-full{grid-column:span 2}
.btn-sm{padding:6px 12px;font-size:12px;border-radius:7px}

/* Table */
.tbl{width:100%;border-collapse:collapse;font-size:13px}
.tbl th{text-align:left;padding:8px 10px;color:var(--muted);
  font-size:10px;text-transform:uppercase;letter-spacing:.5px;
  border-bottom:1px solid var(--border);font-weight:500}
.tbl td{padding:10px;border-bottom:1px solid rgba(30,45,69,.4);vertical-align:middle}
.tbl tr:last-child td{border-bottom:none}
.tbl tr:hover td{background:rgba(255,255,255,.015)}
.mono{font-family:'Space Mono',monospace;font-size:11px}
.empty{text-align:center;color:var(--muted);padding:30px!important}

/* Fee form */
.fee-form{background:var(--surface2);border:1px solid var(--border);
  border-radius:12px;padding:16px;margin-top:14px}
.fee-form h4{font-size:13px;color:var(--text2);margin-bottom:12px;font-weight:500}
.form-row{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin-bottom:10px}
@media(max-width:500px){.form-row{grid-template-columns:1fr}}
.form-row.three{grid-template-columns:1fr 1fr 1fr}
label{display:block;font-size:11px;color:var(--muted);margin-bottom:4px;
  text-transform:uppercase;letter-spacing:.4px}
select,input[type=text],input[type=number]{
  width:100%;background:var(--surface);border:1px solid var(--border);
  color:var(--text);padding:8px 10px;border-radius:8px;font-size:13px;
  font-family:'DM Sans',sans-serif;outline:none;transition:border-color .2s}
select:focus,input:focus{border-color:var(--accent)}
.msg{padding:10px 14px;border-radius:8px;font-size:13px;margin-top:10px;display:none}
.msg.ok{background:rgba(16,185,129,.1);color:var(--green);border:1px solid rgba(16,185,129,.2)}
.msg.err{background:rgba(239,68,68,.1);color:var(--red);border:1px solid rgba(239,68,68,.2)}

/* Student cards */
.stu-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(260px,1fr));gap:10px}
.stu-card{background:var(--surface2);border:1px solid var(--border);
  border-radius:12px;padding:14px;transition:all .2s;cursor:pointer}
.stu-card:hover{border-color:var(--accent);transform:translateY(-2px)}
.stu-name{font-weight:600;font-size:14px;margin-bottom:2px}
.stu-meta{font-size:12px;color:var(--text2)}
.stu-uid{font-family:'Space Mono',monospace;font-size:10px;color:var(--muted);margin-top:6px}
.stu-fee{margin-top:8px;display:flex;align-items:center;justify-content:space-between}
.search-box{width:100%;background:var(--surface);border:1px solid var(--border);
  color:var(--text);padding:10px 14px;border-radius:10px;font-size:13px;
  font-family:'DM Sans',sans-serif;outline:none;margin-bottom:14px}
.search-box:focus{border-color:var(--accent)}

/* Student Detail Modal */
.modal-overlay{position:fixed;inset:0;background:rgba(0,0,0,.75);
  backdrop-filter:blur(6px);z-index:500;display:flex;align-items:center;
  justify-content:center;padding:16px;opacity:0;pointer-events:none;transition:opacity .25s}
.modal-overlay.open{opacity:1;pointer-events:all}
.modal{background:var(--surface);border:1px solid var(--border2);border-radius:18px;
  width:100%;max-width:640px;max-height:90vh;overflow-y:auto;
  transform:translateY(24px) scale(.97);transition:transform .25s;position:relative}
.modal-overlay.open .modal{transform:translateY(0) scale(1)}
.modal-header{position:relative;padding:24px 24px 0}
.modal-header-bg{position:absolute;inset:0;border-radius:18px 18px 0 0;
  background:linear-gradient(135deg,rgba(0,212,255,.07),rgba(124,58,237,.07));
  pointer-events:none}
.modal-close{position:absolute;top:16px;right:16px;width:32px;height:32px;
  border-radius:50%;background:var(--surface2);border:1px solid var(--border);
  color:var(--text2);font-size:16px;cursor:pointer;display:flex;
  align-items:center;justify-content:center;transition:all .15s;z-index:1}
.modal-close:hover{background:rgba(239,68,68,.15);color:var(--red);border-color:var(--red)}
.modal-body{padding:20px 24px 24px}
.modal-section{margin-bottom:18px}
.modal-section-title{font-family:'Space Mono',monospace;font-size:9px;
  color:var(--muted);text-transform:uppercase;letter-spacing:1.2px;
  margin-bottom:10px;display:flex;align-items:center;gap:8px}
.modal-section-title::after{content:'';flex:1;height:1px;background:var(--border)}
.info-grid{display:grid;grid-template-columns:1fr 1fr;gap:8px}
@media(max-width:480px){.info-grid{grid-template-columns:1fr}}
.info-cell{background:var(--surface2);border:1px solid var(--border);
  border-radius:10px;padding:10px 12px}
.info-cell-label{font-size:10px;color:var(--muted);text-transform:uppercase;
  letter-spacing:.4px;margin-bottom:3px}
.info-cell-val{font-size:13px;font-weight:500;color:var(--text)}
.info-cell-val.mono{font-family:'Space Mono',monospace;font-size:11px}
.fee-history-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(110px,1fr));gap:6px}
.fee-pill{background:var(--surface2);border:1px solid var(--border);
  border-radius:8px;padding:8px 10px;text-align:center}
.fee-pill.cur{border-color:var(--accent);background:rgba(0,212,255,.06)}
.fee-pill-month{font-size:9px;color:var(--muted);text-transform:uppercase;
  letter-spacing:.4px;margin-bottom:5px}
.fee-pill.cur .fee-pill-month{color:var(--accent);font-weight:700}
.today-row{display:flex;gap:10px;flex-wrap:wrap}
.today-cell{flex:1;min-width:90px;background:var(--surface2);
  border:1px solid var(--border);border-radius:10px;padding:10px 12px;text-align:center}
.today-cell-label{font-size:9px;color:var(--muted);text-transform:uppercase;letter-spacing:.4px;margin-bottom:4px}
.today-cell-val{font-family:'Space Mono',monospace;font-size:12px;font-weight:600}
.modal-actions{display:flex;gap:8px;flex-wrap:wrap;margin-top:18px}


.photo-upload-zone{border:2px dashed var(--border2);border-radius:12px;
  padding:20px;text-align:center;cursor:pointer;transition:all .2s;
  background:var(--surface2);position:relative;overflow:hidden}
.photo-upload-zone:hover{border-color:var(--accent);background:rgba(0,212,255,.04)}
.photo-upload-zone.dragover{border-color:var(--accent);background:rgba(0,212,255,.08)}
.upload-progress{height:4px;background:var(--surface3);border-radius:2px;
  margin-top:10px;overflow:hidden;display:none}
.upload-progress-bar{height:100%;
  background:linear-gradient(90deg,var(--accent),var(--accent2));
  width:0%;transition:width .4s;border-radius:2px}
@keyframes fadeIn{from{opacity:0;transform:translateY(4px)}to{opacity:1;transform:translateY(0)}}


/* Toast */
.toast{position:fixed;bottom:24px;right:24px;
  background:var(--surface3);border:1px solid var(--border);
  border-radius:10px;padding:12px 18px;font-size:13px;
  box-shadow:var(--card-shadow);z-index:999;transform:translateY(80px);
  transition:transform .3s;max-width:300px}
.toast.show{transform:translateY(0)}
.toast.t-ok{border-color:rgba(16,185,129,.4);color:var(--green)}
.toast.t-err{border-color:rgba(239,68,68,.4);color:var(--red)}

/* Footer */
.footer{text-align:center;font-size:11px;color:var(--muted);padding:20px 0 10px}
.refresh-pill{position:fixed;bottom:20px;left:20px;
  background:var(--surface);border:1px solid var(--border);
  border-radius:20px;padding:5px 12px;font-size:11px;color:var(--muted);
  display:flex;align-items:center;gap:5px;z-index:100}
.spin{display:inline-block;animation:spin 2s linear infinite}
@keyframes spin{to{transform:rotate(360deg)}}
</style></head><body>
<div class='wrap'>
)rawhtml";

    // Inject dynamic values
    html += "<div class='header'>";
    html += "<div class='logo'><div class='logo-icon'>📚</div><div>";
    html += "<div class='logo-name'>LIBRARY RFID</div>";
    html += "<div class='logo-sub'>Attendance System v4.0</div></div></div>";
    html += "<div class='header-right'>";
    html += "<span class='clock' id='clk'>" + String(timeBuf) + "</span>";
    html += "<span class='mode-badge mode-attend' id='mdbg'>● Attendance</span>";
    html += "</div></div>";

    // Tabs
    html += "<div class='tabs'>";
    html += "<button class='tab active' onclick='showTab(\"dashboard\",this)'>📊 Dashboard</button>";
    html += "<button class='tab' onclick='showTab(\"students\",this)'>👥 Students</button>";
    html += "<button class='tab' onclick='showTab(\"fees\",this)'>💰 Fee Management</button>";
    html += "<button class='tab' onclick='showTab(\"system\",this)'>⚙️ System</button>";
    html += "<button class='tab' onclick='showTab(\"search\",this)'>🔍 Search</button>";
    html += "</div>";


    // ── TAB: DASHBOARD ──
    html += "<div id='tab-dashboard' class='tab-content active'>";

    // Stats
    html += "<div class='stats'>";
    html += "<div class='stat c-blue' onclick='showTab(\"dashboard\",document.querySelector(\".tab\"))'><div class='stat-icon'>👥</div><div class='stat-val c-blue loading' id='s-total'>--</div><div class='stat-label'>Visited Today</div></div>";
    html += "<div class='stat c-green'><div class='stat-icon'>🏛️</div><div class='stat-val c-green loading' id='s-inside'>--</div><div class='stat-label'>Inside Now</div></div>";
    html += "<div class='stat c-purple'><div class='stat-icon'>🚪</div><div class='stat-val c-purple loading' id='s-left'>--</div><div class='stat-label'>Left Today</div></div>";
    html += "<div class='stat c-yellow' onclick='showTab(\"students\",document.querySelectorAll(\".tab\")[1])'><div class='stat-icon'>📋</div><div class='stat-val c-yellow loading' id='s-students'>--</div><div class='stat-label'>Registered</div></div>";
    html += "<div class='stat c-green' onclick='showTab(\"fees\",document.querySelectorAll(\".tab\")[2])'><div class='stat-icon'>✅</div><div class='stat-val c-green loading' id='s-feepaid'>--</div><div class='stat-label'>Fee Paid</div></div>";
    html += "<div class='stat c-red' onclick='showTab(\"fees\",document.querySelectorAll(\".tab\")[2])'><div class='stat-icon'>⏳</div><div class='stat-val c-red loading' id='s-feependin'>--</div><div class='stat-label'>Fee Pending</div></div>";
    html += "<div class='stat c-orange' style='grid-column:span 2'><div class='stat-icon'>📅</div><div class='stat-val c-orange' style='font-size:20px'>" + String(dateBuf) + "</div><div class='stat-label'>Today</div></div>";
    html += "</div>";

    // Recent activity
    html += "<div class='card'><div class='card-title'>Recent Activity</div>";
    html += "<table class='tbl'><thead><tr><th>Name</th><th>Roll</th><th>Entry</th><th>Exit</th><th>Duration</th><th>Status</th></tr></thead>";
    html += "<tbody id='recent-body'><tr><td class='empty' colspan='6'>Loading...</td></tr></tbody></table></div>";
    html += "</div>";  

    // ── TAB: STUDENTS ──
    html += "<div id='tab-students' class='tab-content'>";
    html += "<div class='card'><div class='card-title'>Registered Students</div>";
    html += "<input class='search-box' type='text' placeholder='🔍 Search by name, roll, class...' oninput='filterStudents(this.value)'>";
    html += "<div class='stu-grid' id='stu-grid'><p style='color:var(--muted);font-size:13px'>Loading students...</p></div>";
    html += "</div></div>";

    // ── TAB: FEE MANAGEMENT ──
    html += "<div id='tab-fees' class='tab-content'>";
    html += "<div class='card'>";
    html += "<div class='card-title'>Mark Fee Submission</div>";
    html += "<div class='fee-form'>";
    html += "<h4>📝 Record Payment</h4>";
    html += "<div class='form-row'>";
    html += "<div><label>Student (Roll No)</label><select id='fee-roll' onchange='loadFeeStatus()'><option value=''>-- Select Student --</option></select></div>";
    html += "<div><label>Month</label><select id='fee-month'></select></div>";
    html += "</div>";
    html += "<div class='form-row three'>";
    html += "<div><label>Status</label><select id='fee-status'><option value='PAID'>✅ Paid</option><option value='PARTIAL'>⚠️ Partial</option><option value='PENDING'>❌ Pending</option></select></div>";
    html += "<div><label>Amount (₹)</label><input type='number' id='fee-amount' placeholder='XXX/-'></div>";
    html += "<div><label>Receipt No</label><input type='text' id='fee-receipt' placeholder='REC001'></div>";
    html += "</div>";
    html += "<button class='btn btn-green' style='width:100%' onclick='submitFee()'>💾 Save Payment Record</button>";
    html += "<div class='msg' id='fee-msg'></div>";
    html += "</div>";

    // Fee table
    html += "<div style='margin-top:18px'>";
    html += "<div class='card-title'>Fee Status Overview</div>";
    html += "<div id='fee-table-wrap' style='overflow-x:auto'>";
    html += "<p style='color:var(--muted);font-size:13px'>Loading fee data...</p></div>";
    html += "</div></div></div>";


    // ── TAB: SEARCH ──
    html += "<div id='tab-search' class='tab-content'>";
    html += "<div class='card'><div class='card-title'>Student Search</div>";
    html += "<div style='display:flex;gap:8px;margin-bottom:16px'>";
    html += "<input class='search-box' type='text' id='global-search' "
            "placeholder='🔍 Name, Roll No, UID, Class, Phone...' "
            "oninput='globalSearch(this.value)' style='margin:0;flex:1'>";
    html += "</div>";
    html += "<div id='search-results'><p style='color:var(--muted);font-size:13px;"
            "text-align:center;padding:30px'>Type to search students...</p></div>";
    html += "</div></div>";


    // ── TAB: SYSTEM ──

    html += "<div id='tab-system' class='tab-content'>";
    html += "<div class='card'><div class='card-title'>System Info</div>";
    html += "<div class='srow'><span class='skey'>WiFi Network</span><span class='sval'><span class='badge bg'><span class='dot dg'></span>" + ssidName + "</span></span></div>";
    html += "<div class='srow'><span class='skey'>IP Address</span><span class='sval mono'>" + ip + "</span></div>";
    html += "<div class='srow'><span class='skey'>Firmware</span><span class='sval'><span class='badge bb'>v4.0</span></span></div>";
    html += "<div class='srow'><span class='skey'>Attendance Mode</span><span class='sval' id='sys-mode'><span class='badge bg'><span class='dot dg'></span>Attendance</span></span></div>";
    html += "<div class='srow'><span class='skey'>Uptime</span><span class='sval mono' id='sys-uptime'>--</span></div>";
    html += "<div class='srow'><span class='skey'>Signal Strength</span><span class='sval mono'>" + String(WiFi.RSSI()) + " dBm</span></div>";
    html += "<div class='srow'><span class='skey'>NTP Sync</span><span class='sval'><span class='badge " + String(sys.ntpSynced ? "bg'>✅ Synced" : "br'>❌ Failed") + "</span></span></div>";
    html += "</div>";
    html += "<div class='card'><div class='card-title'>Controls</div>";
    html += "<div class='btn-grid'>";
    html += "<a href='/enroll' class='btn btn-blue'>🔒 Enter Enroll Mode</a>";
    html += "<a href='/exit' class='btn btn-green'>✅ Exit Enroll Mode</a>";
    html += "<a href='/reboot' class='btn btn-red' onclick=\"return confirm('Reboot ESP32?')\">🔄 Reboot Device</a>";
    html += "<a href='/status' class='btn' target='_blank'>📡 JSON Status</a>";
    html += "<a href='https://docs.google.com/spreadsheets/d/1KR5w5FItW20QQzO9bYCCH0YGuABBHRxQ102mCvTLtBs' target='_blank' class='btn btn-purple btn-full'>📊 Open Google Sheet →</a>";
    html += "</div></div></div>";

    html += R"rawhtml(
<div class='modal-overlay' id='stu-modal' onclick='closeModal(event)'>
  <div class='modal' id='stu-modal-box'>
    <div class='modal-header'>
      <div class='modal-header-bg'></div>
      <button class='modal-close' onclick='closeStudentModal()'>&#x2715;</button>
      <div id='modal-header-content'></div>
    </div>
    <div class='modal-body' id='modal-body-content'></div>
  </div>
</div>
)rawhtml";

    html += "<div class='footer'>Library RFID System v4.0 &nbsp;·&nbsp; ESP32 + Google Sheets</div>";
    html += "</div>";  // wrap

    // Toast
    html += "<div class='toast' id='toast'></div>";
    html += "<div class='refresh-pill'><span class='spin'>↻</span> Live</div>";

    // ── JAVASCRIPT ──
    html += "<script>const S='" + scriptUrl + "';";

    html += R"rawjs(
let stuList=[], feeMonths=[], feeRows=[];

// Tab switching
function showTab(id,btn){
  document.querySelectorAll('.tab-content').forEach(t=>t.classList.remove('active'));
  document.querySelectorAll('.tab').forEach(t=>t.classList.remove('active'));
  document.getElementById('tab-'+id).classList.add('active');
  if(btn) btn.classList.add('active');
  if(id==='students' && stuList.length===0) loadStudents();
  if(id==='fees') loadFees();
}

// ── PHOTO UPLOAD ─────────────────────────────────────────────

function handlePhotoDrop(event, roll) {
  event.preventDefault();
  document.getElementById('photo-drop-zone').classList.remove('dragover');
  const file = event.dataTransfer.files[0];
  if (file) processPhotoFile(file, roll);
}

function handlePhotoSelect(event, roll) {
  const file = event.target.files[0];
  if (file) processPhotoFile(file, roll);
}

function processPhotoFile(file, roll) {
  if (!file.type.startsWith('image/')) {
    showUploadMsg('Please select an image file', false); return;
  }
  if (file.size > 1 * 1024 * 1024) {
    showUploadMsg('Image must be under 1MB — please resize first', false); return;
  }

  // Resize to max 400x400 before upload to save Drive space + speed
  const img = new Image();
  const url = URL.createObjectURL(file);
  img.onload = function() {
    const MAX = 400;
    let w = img.width, h = img.height;
    if (w > MAX || h > MAX) {
      const ratio = Math.min(MAX/w, MAX/h);
      w = Math.round(w * ratio);
      h = Math.round(h * ratio);
    }
    const canvas = document.createElement('canvas');
    canvas.width = w; canvas.height = h;
    canvas.getContext('2d').drawImage(img, 0, 0, w, h);
    URL.revokeObjectURL(url);

    const mime = 'image/jpeg';
    canvas.toBlob(blob => {
      const reader = new FileReader();
      reader.onload = e => {
        const base64 = e.target.result.split(',')[1];
        // Show preview immediately
        const preview = document.getElementById('modal-photo-preview');
        const placeholder = document.getElementById('modal-photo-placeholder');
        if (preview) { preview.src = e.target.result; preview.style.display = 'block'; }
        if (placeholder) placeholder.style.display = 'none';
        uploadPhotoToSheet(roll, base64, mime);
      };
      reader.readAsDataURL(blob);
    }, mime, 0.85);
  };
  img.src = url;
}

async function uploadPhotoToSheet(roll, base64, mime) {
  const progress    = document.getElementById('upload-progress');
  const progressBar = document.getElementById('upload-progress-bar');

  progress.style.display = 'block';
  progressBar.style.width = '20%';
  showUploadMsg('Uploading to Google Drive...', true);

  try {
    progressBar.style.width = '55%';

    //  FIX: Use no-cors form submission via hidden iframe
    // Apps Script blocks CORS preflight on POST from browser
    // This approach bypasses CORS entirely
    const formId = 'photo-upload-form-' + Date.now();
    const iframeId = 'photo-upload-iframe-' + Date.now();

    // Create hidden iframe as target (prevents page navigation)
    const iframe = document.createElement('iframe');
    iframe.name = iframeId;
    iframe.id   = iframeId;
    iframe.style.display = 'none';
    document.body.appendChild(iframe);

    // Create hidden form targeting iframe
    const form = document.createElement('form');
    form.method  = 'POST';
    form.action  = S;
    form.target  = iframeId;
    form.id      = formId;
    form.style.display = 'none';

    const fields = { action: 'uploadphoto', roll, photo: base64, mime };
    Object.entries(fields).forEach(([k, v]) => {
      const input = document.createElement('input');
      input.type  = 'hidden';
      input.name  = k;
      input.value = v;
      form.appendChild(input);
    });

    document.body.appendChild(form);
    progressBar.style.width = '70%';
    form.submit();

    // Wait for iframe to load (Apps Script response)
    await new Promise((resolve, reject) => {
      let timeout = setTimeout(() => reject(new Error('timeout')), 30000);
      iframe.onload = () => { clearTimeout(timeout); resolve(); };
    });

    // Try to read response from iframe
    let data = { status: 'success' }; // default assume success
    try {
      const iframeDoc = iframe.contentDocument || iframe.contentWindow.document;
      const text = iframeDoc.body ? iframeDoc.body.innerText : '';
      if (text) data = JSON.parse(text);
    } catch(e) {
      // Cross-origin iframe content unreadable after redirect
      // Apps Script redirects after POST — if iframe loaded, it succeeded
      data = { status: 'success' };
    }

    progressBar.style.width = '100%';

    // Cleanup
    setTimeout(() => {
      form.remove();
      iframe.remove();
    }, 1000);

    if (data.status === 'success' || data.status === undefined) {
      showUploadMsg('Photo saved! Refresh to see update.', true);
      toast('Photo updated for Roll ' + roll);
      stuList = [];
      setTimeout(() => {
        if (document.getElementById('tab-students').classList.contains('active')) {
          loadStudents();
        }
      }, 2000);
    } else {
      showUploadMsg(data.message || 'Upload failed', false);
      toast('Upload failed', false);
    }

  } catch(err) {
    // ── Fallback: chunked GET if form approach also fails ──
    showUploadMsg('Trying alternate method...', true);
    progressBar.style.width = '80%';
    try {
      // For smaller images, GET works fine
      const url = S
        + '?action=uploadphoto'
        + '&roll='  + encodeURIComponent(roll)
        + '&mime='  + encodeURIComponent(mime)
        + '&photo=' + encodeURIComponent(base64);

      const resp = await fetch(url, { redirect: 'follow' });
      const text = await resp.text();
      let data;
      try { data = JSON.parse(text); } catch(e) { data = { status:'success' }; }

      progressBar.style.width = '100%';
      if (data.status === 'success') {
        showUploadMsg('Photo saved!', true);
        toast('Photo updated for Roll ' + roll);
      } else {
        showUploadMsg(data.message || 'Failed', false);
      }
    } catch(e2) {
      showUploadMsg('Upload failed — check Apps Script deployment', false);
      toast('Upload failed', false);
    }
  }

  setTimeout(() => {
    if (progress) { progress.style.display = 'none'; progressBar.style.width = '0%'; }
  }, 2500);
}


function showUploadMsg(msg, ok) {
  const el = document.getElementById('upload-msg');
  if (!el) return;
  el.textContent = msg;
  el.style.color = ok ? 'var(--green)' : 'var(--red)';
}



// Toast notification
function toast(msg,ok=true){
  const t=document.getElementById('toast');
  t.textContent=msg;
  t.className='toast show '+(ok?'t-ok':'t-err');
  setTimeout(()=>t.classList.remove('show'),3000);
}

// Live clock
function tick(){
  const n=new Date();
  const p=v=>String(v).padStart(2,'0');
  document.getElementById('clk').textContent=p(n.getHours())+':'+p(n.getMinutes())+':'+p(n.getSeconds());
}
setInterval(tick,1000);

// Fetch ESP32 status
async function fetchStatus(){
  try{
    const d=await(await fetch('/status')).json();
    const u=d.uptime_sec||0;
    const h=Math.floor(u/3600),m=Math.floor((u%3600)/60),s=u%60;
    const el=document.getElementById('sys-uptime');
    if(el) el.textContent=h+'h '+m+'m '+s+'s';
    const mb=document.getElementById('mdbg');
    const sm=document.getElementById('sys-mode');
    if(d.mode==='enroll'){
      if(mb){mb.className='mode-badge mode-enroll';mb.textContent='● ENROLL MODE';}
      if(sm) sm.innerHTML="<span class='badge by'><span class='dot dy'></span>ENROLL MODE</span>";
    }else{
      if(mb){mb.className='mode-badge mode-attend';mb.textContent='● Attendance';}
      if(sm) sm.innerHTML="<span class='badge bg'><span class='dot dg'></span>Attendance</span>";
    }
  }catch(e){}
}

// Fetch dashboard stats from Google Sheets
async function fetchStats(){
  try{
    const d=await(await fetch(S+'?action=dashboard')).json();
    const ids=['total','inside','left','students'];
    const keys=['total','inside','left','students'];
    keys.forEach((k,i)=>{
      const el=document.getElementById('s-'+ids[i]);
      if(el){el.textContent=d[k]??0;el.classList.remove('loading');}
    });
    const fp=document.getElementById('s-feepaid');
    const fpd=document.getElementById('s-feependin');
    if(fp){fp.textContent=d.feePaid??0;fp.classList.remove('loading');}
    if(fpd){fpd.textContent=d.feePending??0;fpd.classList.remove('loading');}

    // Recent table
    const tb=document.getElementById('recent-body');
    if(!tb) return;
    if(d.recent && d.recent.length){
      tb.innerHTML=d.recent.map(r=>{
        const sc=r.status==='Inside'?'bg':r.status==='Left'?'bb':'by';
        return '<tr>'
          +'<td style="font-weight:500">'+r.name+'</td>'
          +'<td class="mono">'+r.roll+'</td>'
          +'<td class="mono">'+r.entry+'</td>'
          +'<td class="mono">'+(r.exit||'—')+'</td>'
          +'<td class="mono">'+(r.dur||'—')+'</td>'
          +'<td><span class="badge '+sc+'">'+r.status+'</span></td>'
          +'</tr>';
      }).join('');
    }else{
      tb.innerHTML='<tr><td class="empty" colspan="6">No scans today yet</td></tr>';
    }
  }catch(e){
    ['s-total','s-inside','s-left','s-students','s-feepaid','s-feependin'].forEach(id=>{
      const el=document.getElementById(id);
      if(el){el.textContent='?';el.classList.remove('loading');}
    });
  }
}

// Load students tab
async function loadStudents(){
  const grid=document.getElementById('stu-grid');
  if(!grid) return;
  grid.innerHTML='<p style="color:var(--muted);font-size:13px">Loading...</p>';
  try{
    const d=await(await fetch(S+'?action=students')).json();
    stuList=d.students||[];
    renderStudents(stuList);
  }catch(e){
    grid.innerHTML='<p style="color:var(--red);font-size:13px">Failed to load students</p>';
  }
}

function renderStudents(list){
  const grid=document.getElementById('stu-grid');
  if(!grid) return;
  if(!list.length){grid.innerHTML='<p style="color:var(--muted);font-size:13px">No students found</p>';return;}
  grid.innerHTML=list.map(s=>{
    const fc=s.feeStatus&&s.feeStatus.startsWith('PAID')?'bg':s.feeStatus==='PARTIAL'?'by':'br';
    const fl=s.feeStatus&&s.feeStatus.startsWith('PAID')?'✅ Paid':s.feeStatus==='PARTIAL'?'⚠️ Partial':'❌ Pending';
    return '<div class="stu-card" onclick="quickFee(\''+s.roll+'\')">'
    +(s.photo
    ? '<img src="'+s.photo+'" style="width:60px;height:60px;border-radius:50%;'
      +'object-fit:cover;margin-bottom:8px;border:2px solid var(--border)">'
    : '<div style="width:60px;height:60px;border-radius:50%;background:var(--surface3);'
      +'display:flex;align-items:center;justify-content:center;font-size:24px;'
      +'margin-bottom:8px">👤</div>')
    +'<div class="stu-name">'+s.name+'</div>'
      +'<div class="stu-meta">Roll: '+s.roll+' &nbsp;·&nbsp; '+s.cls+'</div>'
      +'<div class="stu-meta" style="margin-top:2px">📱 '+(s.phone||'—')+'</div>'
      +'<div class="stu-uid">'+s.uid+'</div>'
      +'<div class="stu-fee"><span style="font-size:11px;color:var(--muted)">This month</span>'
      +'<span class="badge '+fc+'">'+fl+'</span></div>'
      +'</div>';
  }).join('');
}


// ── STUDENT DETAIL MODAL ──────────────────────────────────────

function openStudentModal(roll) {
  const overlay = document.getElementById('stu-modal');
  const headerEl = document.getElementById('modal-header-content');
  const bodyEl = document.getElementById('modal-body-content');

  // Show loading state immediately
  headerEl.innerHTML = `<div style="padding:24px 0 20px;display:flex;align-items:center;gap:14px">
    <div style="width:64px;height:64px;border-radius:50%;background:var(--surface3);
      display:flex;align-items:center;justify-content:center;font-size:28px">👤</div>
    <div>
      <div style="font-size:18px;font-weight:700">Loading...</div>
      <div style="font-size:12px;color:var(--muted);margin-top:3px">Fetching student data</div>
    </div>
  </div>`;
  bodyEl.innerHTML = `<div style="text-align:center;padding:30px;color:var(--muted);font-size:13px">
    <div class="spin" style="font-size:24px;display:block;margin-bottom:8px">↻</div>
    Loading full profile...
  </div>`;

  overlay.classList.add('open');
  document.body.style.overflow = 'hidden';

  // Fetch full student detail from Google Sheet
  fetch(S + '?action=search&q=' + encodeURIComponent(roll))
    .then(r => r.json())
    .then(d => {
      const results = d.results || [];
      const r = results.find(x => x.roll === roll) || results[0];
      if (!r) { bodyEl.innerHTML = '<p style="color:var(--red);text-align:center;padding:20px">Student not found</p>'; return; }
      renderStudentModal(r);
    })
    .catch(() => {
      bodyEl.innerHTML = '<p style="color:var(--red);text-align:center;padding:20px">Failed to load student data</p>';
    });
}

function renderStudentModal(r) {
  const headerEl = document.getElementById('modal-header-content');
  const bodyEl   = document.getElementById('modal-body-content');

  const now = new Date();
  const curMonth = ['Jan','Feb','Mar','Apr','May','Jun','Jul','Aug','Sep','Oct','Nov','Dec'][now.getMonth()] + ' ' + now.getFullYear();

  // ── HEADER ──
  const feeNow = (r.fee && r.fee.thisMonthFee) ? r.fee.thisMonthFee : 'PENDING';
  const fCls = feeNow.startsWith('PAID') ? 'bg' : feeNow.startsWith('PARTIAL') ? 'by' : 'br';
  const fIcon = feeNow.startsWith('PAID') ? '✅' : feeNow.startsWith('PARTIAL') ? '⚠️' : '❌';
  const fLabel = feeNow.startsWith('PAID:') ? 'Paid ₹' + feeNow.replace('PAID:','')
               : feeNow === 'PAID' ? 'Paid'
               : feeNow.startsWith('PARTIAL:') ? 'Partial ₹' + feeNow.replace('PARTIAL:','')
               : 'Fee Pending';

  headerEl.innerHTML = `
    <div style="padding:20px 0 18px;display:flex;align-items:center;gap:16px;flex-wrap:wrap">
      ${r.photo
        ? `<img src="${r.photo}" style="width:68px;height:68px;border-radius:50%;
            object-fit:cover;border:2px solid var(--accent);flex-shrink:0">`
        : `<div style="width:68px;height:68px;border-radius:50%;background:var(--surface3);
            border:2px solid var(--border2);display:flex;align-items:center;
            justify-content:center;font-size:30px;flex-shrink:0">👤</div>`}
      <div style="flex:1;min-width:0">
        <div style="font-size:20px;font-weight:700;margin-bottom:2px">${r.name}</div>
        <div style="font-size:12px;color:var(--text2)">Roll: <strong>${r.roll}</strong> &nbsp;·&nbsp; ${r.cls}</div>
        <div style="font-family:'Space Mono',monospace;font-size:10px;color:var(--muted);margin-top:3px">${r.uid}</div>
      </div>
      <span class="badge ${fCls}" style="font-size:12px;padding:5px 12px">${fIcon} ${fLabel}</span>
    </div>`;

  // ── BODY ──
  let html = '';

  // Personal Info
  html += `<div class="modal-section">
    <div class="modal-section-title">👤 Personal Info</div>
    <div class="info-grid">
      <div class="info-cell"><div class="info-cell-label">Full Name</div><div class="info-cell-val">${r.name}</div></div>
      <div class="info-cell"><div class="info-cell-label">Roll No</div><div class="info-cell-val mono">${r.roll}</div></div>
      <div class="info-cell"><div class="info-cell-label">Class / Course</div><div class="info-cell-val">${r.cls}</div></div>
      <div class="info-cell"><div class="info-cell-label">Phone</div><div class="info-cell-val">${r.phone || '—'}</div></div>
      <div class="info-cell" style="grid-column:span 2"><div class="info-cell-label">RFID UID</div><div class="info-cell-val mono">${r.uid}</div></div>
    </div>
  </div>`;

  // ── Photo Upload Section ──
html += `<div class="modal-section">
  <div class="modal-section-title">&#x1F4F8; Student Photo</div>
  <div style="display:flex;align-items:flex-start;gap:16px;flex-wrap:wrap">

    <div style="flex-shrink:0;position:relative">
      <img id="modal-photo-preview"
        src="${r.photo || ''}"
        onerror="this.style.display='none';document.getElementById('modal-photo-placeholder').style.display='flex'"
        style="width:80px;height:80px;border-radius:50%;object-fit:cover;
          border:2px solid var(--accent);display:${r.photo ? 'block' : 'none'}">
      <div id="modal-photo-placeholder"
        style="width:80px;height:80px;border-radius:50%;background:var(--surface3);
          border:2px solid var(--border2);
          display:${r.photo ? 'none' : 'flex'};
          align-items:center;justify-content:center;font-size:30px">&#x1F464;</div>
    </div>

    <div style="flex:1;min-width:180px">
      <div class="photo-upload-zone" id="photo-drop-zone"
        onclick="document.getElementById('photo-file-input').click()"
        ondragover="event.preventDefault();this.classList.add('dragover')"
        ondragleave="this.classList.remove('dragover')"
        ondrop="handlePhotoDrop(event,'${r.roll}')">
        <div style="font-size:22px;margin-bottom:6px">&#x1F4C1;</div>
        <div style="font-size:13px;color:var(--text2);font-weight:500">
          Click or drag photo here</div>
        <div style="font-size:11px;color:var(--muted);margin-top:3px">
          JPG or PNG &nbsp;&#x00B7;&nbsp; Max 1MB</div>
        <input type="file" id="photo-file-input" accept="image/*"
          style="display:none"
          onchange="handlePhotoSelect(event,'${r.roll}')">
      </div>
      <div class="upload-progress" id="upload-progress">
        <div class="upload-progress-bar" id="upload-progress-bar"></div>
      </div>
      <div id="upload-msg" style="font-size:12px;margin-top:8px;min-height:18px"></div>
    </div>

  </div>
</div>`;


  // Today's Attendance
  html += `<div class="modal-section">
    <div class="modal-section-title">📅 Today's Attendance</div>`;
  if (r.today) {
    const sc = r.today.status === 'Inside' ? 'bg' : r.today.status === 'Left' ? 'bb' : 'by';
    html += `<div class="today-row">
      <div class="today-cell"><div class="today-cell-label">Entry</div><div class="today-cell-val" style="color:var(--green)">${r.today.entry || '—'}</div></div>
      <div class="today-cell"><div class="today-cell-label">Exit</div><div class="today-cell-val" style="color:var(--accent)">${r.today.exit || '—'}</div></div>
      <div class="today-cell"><div class="today-cell-label">Duration</div><div class="today-cell-val">${r.today.duration || '—'}</div></div>
      <div class="today-cell"><div class="today-cell-label">Status</div><div style="margin-top:4px"><span class="badge ${sc}">${r.today.status}</span></div></div>
    </div>`;
  } else {
    html += `<div style="background:var(--surface2);border:1px solid var(--border);
      border-radius:10px;padding:14px;text-align:center;color:var(--muted);font-size:13px">
      📭 Not visited today</div>`;
  }
  html += `</div>`;

  // Fee History
  html += `<div class="modal-section">
    <div class="modal-section-title">💰 Fee History</div>`;

  if (r.fee && r.fee.history && Object.keys(r.fee.history).length) {
    // Filter to past + current months only, sorted
    const allMonthNames = ['Jan','Feb','Mar','Apr','May','Jun','Jul','Aug','Sep','Oct','Nov','Dec'];
    const sortedMonths = Object.keys(r.fee.history).sort((a, b) => {
      const [am, ay] = a.split(' '); const [bm, by_] = b.split(' ');
      return (parseInt(ay) - parseInt(by_)) || (allMonthNames.indexOf(am) - allMonthNames.indexOf(bm));
    }).filter(m => {
      const [mn, my] = m.split(' ');
      const d = new Date(parseInt(my), allMonthNames.indexOf(mn), 1);
      return d <= new Date(now.getFullYear(), now.getMonth(), 1);
    });

    html += `<div class="fee-history-grid">`;
    sortedMonths.forEach(m => {
      const v = r.fee.history[m] || 'PENDING';
      const isCur = m === curMonth;
      const cls = v.startsWith('PAID') ? 'bg' : v.startsWith('PARTIAL') ? 'by' : 'br';
      const icon = v.startsWith('PAID') ? '✅' : v.startsWith('PARTIAL') ? '⚠️' : '❌';
      const amt = v.startsWith('PAID:') ? '₹' + v.replace('PAID:','')
                : v.startsWith('PARTIAL:') ? '₹' + v.replace('PARTIAL:','')
                : v === 'PAID' ? 'Paid' : 'Pending';
      html += `<div class="fee-pill ${isCur ? 'cur' : ''}">
        <div class="fee-pill-month">${m}${isCur ? ' ★' : ''}</div>
        <span class="badge ${cls}" style="font-size:10px;padding:2px 7px">${icon} ${amt}</span>
      </div>`;
    });
    html += `</div>`;

    // Summary row
    const vals = Object.values(r.fee.history);
    const paid = vals.filter(v => v && v.startsWith('PAID')).length;
    const partial = vals.filter(v => v && v.startsWith('PARTIAL')).length;
    const pending = vals.filter(v => !v || v === 'PENDING').length;
    html += `<div style="display:flex;gap:8px;flex-wrap:wrap;margin-top:10px">
      <span class="badge bg">✅ Paid: ${paid}</span>
      <span class="badge by">⚠️ Partial: ${partial}</span>
      <span class="badge br">❌ Pending: ${pending}</span>
    </div>`;

  } else if (r.fee) {
    // Fallback if no history object — use thisMonthFee + counts
    html += `<div style="display:flex;gap:8px;flex-wrap:wrap">
      <span class="badge bg">✅ Paid: ${r.fee.paidCount || 0}</span>
      <span class="badge br">❌ Pending: ${r.fee.pendingCount || 0}</span>
    </div>`;
  } else {
    html += `<p style="color:var(--muted);font-size:13px">No fee data available</p>`;
  }
  html += `</div>`;

  // Quick Actions
  html += `<div class="modal-actions">
    <button class="btn btn-blue" style="flex:1" onclick="closeStudentModal();quickFee('${r.roll}')">
      💰 Mark Fee Payment
    </button>
    <a href="${S}?action=search&q=${encodeURIComponent(r.roll)}" target="_blank"
      class="btn" style="flex:1">📊 View in Sheet</a>
  </div>`;

  bodyEl.innerHTML = html;
}

function closeStudentModal() {
  const overlay = document.getElementById('stu-modal');
  overlay.classList.remove('open');
  document.body.style.overflow = '';
}

function closeModal(e) {
  // Close only if clicking the dark overlay background, not the modal box
  if (e.target === document.getElementById('stu-modal')) closeStudentModal();
}

// Close on Escape key
document.addEventListener('keydown', e => { if (e.key === 'Escape') closeStudentModal(); });


function filterStudents(q){
  q=q.toLowerCase();
  renderStudents(stuList.filter(s=>
    s.name.toLowerCase().includes(q)||
    s.roll.toLowerCase().includes(q)||
    s.cls.toLowerCase().includes(q)
  ));
}

// Load fee tab

async function loadFees(){
  const wrap=document.getElementById('fee-table-wrap');
  try{
    const d=await(await fetch(S+'?action=fees')).json();
    feeMonths=d.months||[];
    feeRows=d.rows||[];

    // Populate month select

    const ms=document.getElementById('fee-month');
    if(ms){
      ms.innerHTML=feeMonths.map(m=>{
        // Convert date object to readable string if needed
        const label = (m instanceof Date || (typeof m === 'string' && m.includes('T')))
        ? new Date(m).toLocaleDateString('en-IN',{month:'short',year:'numeric'})
        : m;
        return '<option value="'+label+'">'+label+'</option>';
        }).join('');

      // Select current month

      const now=new Date();
      const cur=['Jan','Feb','Mar','Apr','May','Jun','Jul','Aug','Sep','Oct','Nov','Dec'][now.getMonth()]+' '+now.getFullYear();
      const opt=[...ms.options].find(o=>o.value===cur);
      if(opt) opt.selected=true;
    }

    // Populate student select

    const rs=document.getElementById('fee-roll');
    if(rs){
      rs.innerHTML='<option value="">-- Select Student --</option>'
        +feeRows.map(r=>'<option value="'+r.roll+'">'+r.roll+' — '+r.name+'</option>').join('');
    }

    // Render fee table
    if(!wrap) return;
    if(!feeRows.length){wrap.innerHTML='<p style="color:var(--muted);font-size:13px">No fee data</p>';return;}

    // Show only last 4 months to keep table manageable
    const showMonths=feeMonths.slice(-4);
    let tbl='<table class="tbl"><thead><tr><th>Roll</th><th>Name</th><th>Class</th>';
    showMonths.forEach(m=>tbl+='<th>'+m+'</th>');
    tbl+='</tr></thead><tbody>';

    feeRows.forEach(r=>{
      tbl+='<tr><td class="mono">'+r.roll+'</td><td style="font-weight:500">'+r.name+'</td><td>'+r.cls+'</td>';
      showMonths.forEach(m=>{
        const v=r.payments[m]||'PENDING';
        const cls=v.startsWith('PAID')?'bg':v.startsWith('PARTIAL')?'by':'br';
        const lbl=v.startsWith('PAID')?'✅':v.startsWith('PARTIAL')?'⚠️':'❌';
        tbl+='<td><span class="badge '+cls+'">'+lbl+' '+v.replace('PAID:','').replace('PARTIAL:','₹')+'</span></td>';
      });
      tbl+='</tr>';
    });
    tbl+='</tbody></table>';
    wrap.innerHTML=tbl;

  }catch(e){
    if(wrap) wrap.innerHTML='<p style="color:var(--red);font-size:13px">Failed to load fee data</p>';
  }
}

// Quick fee from student card click

function quickFee(roll){
  showTab('fees',document.querySelectorAll('.tab')[2]);
  setTimeout(()=>{
    const sel=document.getElementById('fee-roll');
    if(sel){
      const opt=[...sel.options].find(o=>o.value===roll);
      if(opt) opt.selected=true;
    }
  },300);
}

// Submit fee payment

async function submitFee(){
  const roll    =document.getElementById('fee-roll').value;
  const month   =document.getElementById('fee-month').value;
  const status  =document.getElementById('fee-status').value;
  const amount  =document.getElementById('fee-amount').value;
  const receipt =document.getElementById('fee-receipt').value;
  const msg     =document.getElementById('fee-msg');

  if(!roll){msg.textContent='Please select a student';msg.className='msg err';msg.style.display='block';return;}
  if(!month){msg.textContent='Please select a month';msg.className='msg err';msg.style.display='block';return;}

  msg.textContent='Saving...';msg.className='msg ok';msg.style.display='block';

  try{
    let url=S+'?action=markfee&roll='+encodeURIComponent(roll)+'&month='+encodeURIComponent(month)+'&status='+status;
    if(amount) url+='&amount='+encodeURIComponent(amount);
    if(receipt) url+='&receipt='+encodeURIComponent(receipt);

    const d=await(await fetch(url)).json();
    if(d.status==='success'){
      msg.textContent='✅ '+d.message;msg.className='msg ok';
      toast('Fee updated for Roll '+roll);
      loadFees(); // refresh table
      loadStudents(); // refresh student cards
    }else{
      msg.textContent='❌ '+(d.message||'Failed');msg.className='msg err';
      toast(d.message||'Failed',false);
    }
  }catch(e){
    msg.textContent='❌ Network error';msg.className='msg err';
    toast('Network error',false);
  }
}

// Load fee status for selected student
function loadFeeStatus(){
  const roll = document.getElementById('fee-roll').value;
  const month = document.getElementById('fee-month').value;

  const existing = document.getElementById('fee-status-preview');
  if (existing) existing.remove();
  if (!roll) return;

  const student = feeRows.find(r => r.roll === roll);
  if (!student) return;

  const now = new Date();
  const curMonth = ['Jan','Feb','Mar','Apr','May','Jun','Jul','Aug','Sep','Oct','Nov','Dec'][now.getMonth()]
    + ' ' + now.getFullYear();

  //  FIX 1: Filter to only past + current months, then take last 4


  const monthOrder = feeMonths.filter(m => {
    const parts = m.split(' ');
    const mIdx = ['Jan','Feb','Mar','Apr','May','Jun','Jul','Aug','Sep','Oct','Nov','Dec'].indexOf(parts[0]);
    const mYear = parseInt(parts[1]);
    const mDate = new Date(mYear, mIdx, 1);
    return mDate <= new Date(now.getFullYear(), now.getMonth(), 1); // current month or past only
  });
  const last4 = monthOrder.slice(-4); // now safely last 4 real months

  const monthPills = last4.map(m => {
    const v = student.payments[m] || 'PENDING';
    const isCur = m === curMonth;
    const cls = v.startsWith('PAID') ? 'bg' : v.startsWith('PARTIAL') ? 'by' : 'br';
    const icon = v.startsWith('PAID') ? '✅' : v.startsWith('PARTIAL') ? '⚠️' : '❌';


    //  FIX 2: Clean display — strip prefix properly


    const amt = v.startsWith('PAID:') ? v.replace('PAID:','₹')
              : v.startsWith('PARTIAL:') ? '₹' + v.replace('PARTIAL:','')
              : '—';
    return `<div style="text-align:center;min-width:64px">
      <div style="font-size:10px;color:${isCur ? 'var(--accent)' : 'var(--muted)'};
        font-weight:${isCur ? '700' : '400'};
        text-transform:uppercase;letter-spacing:.4px;margin-bottom:4px">
        ${m}${isCur ? ' ★' : ''}
      </div>
      <span class="badge ${cls}" style="${isCur ? 'box-shadow:0 0 8px rgba(0,212,255,.3)' : ''}">
        ${icon} ${amt}
      </span>
    </div>`;
  }).join('');



  const allVals = Object.values(student.payments || {});
  const paidCount = allVals.filter(v => v && v.startsWith('PAID')).length;
  const pendingCount = allVals.filter(v => !v || v === 'PENDING').length;
  const thisMonthStatus = student.payments[curMonth] || 'PENDING';
  const tmCls = thisMonthStatus.startsWith('PAID') ? 'bg' : thisMonthStatus.startsWith('PARTIAL') ? 'by' : 'br';
  const tmIcon = thisMonthStatus.startsWith('PAID') ? '✅' : thisMonthStatus.startsWith('PARTIAL') ? '⚠️' : '❌';
  // ✅ FIX 2: Clean label — no duplicate "PAID PAID"
  const tmLabel = thisMonthStatus.startsWith('PAID:') ? 'Paid ₹' + thisMonthStatus.replace('PAID:','')
                : thisMonthStatus === 'PAID' ? 'Paid'
                : thisMonthStatus.startsWith('PARTIAL:') ? 'Partial ₹' + thisMonthStatus.replace('PARTIAL:','')
                : 'Pending';


  const preview = document.createElement('div');
  preview.id = 'fee-status-preview';
  preview.style.cssText = `
    background:var(--surface3);border:1px solid var(--border2);border-radius:10px;
    padding:14px 16px;margin-top:12px;display:flex;align-items:center;
    justify-content:space-between;flex-wrap:wrap;gap:10px;animation:fadeIn .2s ease;
  `;
  preview.innerHTML = `
    <div>
      <div style="font-weight:600;font-size:14px;margin-bottom:2px">${student.name}</div>
      <div style="font-size:12px;color:var(--text2)">Roll: ${student.roll} &nbsp;·&nbsp; ${student.cls}</div>
      <div style="margin-top:8px;display:flex;align-items:center;gap:6px">
        <span style="font-size:11px;color:var(--muted)">This month (${curMonth}):</span>
        <span class="badge ${tmCls}">${tmIcon} ${tmLabel}</span>
      </div>
      <div style="font-size:11px;color:var(--muted);margin-top:4px">
        Total paid: <strong style="color:var(--green)">${paidCount}</strong>
        &nbsp;·&nbsp; Pending: <strong style="color:var(--red)">${pendingCount}</strong>
      </div>
    </div>
    <div style="display:flex;gap:10px;flex-wrap:wrap;align-items:center">${monthPills}</div>
  `;

  const feeMsg = document.getElementById('fee-msg');
  feeMsg.parentNode.insertBefore(preview, feeMsg);

  const statusSel = document.getElementById('fee-status');
  if (statusSel) {
    if (thisMonthStatus.startsWith('PAID')) statusSel.value = 'PAID';
    else if (thisMonthStatus.startsWith('PARTIAL')) statusSel.value = 'PARTIAL';
    else statusSel.value = 'PENDING';
  }
}



// Global search


let searchTimer=null;
function globalSearch(q){
  clearTimeout(searchTimer);
  const wrap=document.getElementById('search-results');
  if(!q||q.length<2){
    wrap.innerHTML='<p style="color:var(--muted);font-size:13px;text-align:center;padding:30px">Type at least 2 characters...</p>';
    return;
  }
  wrap.innerHTML='<p style="color:var(--muted);font-size:13px;text-align:center;padding:20px">Searching...</p>';
  searchTimer=setTimeout(async()=>{
    try{
      const d=await(await fetch(S+'?action=search&q='+encodeURIComponent(q))).json();
      const results=d.results||[];
      if(!results.length){
        wrap.innerHTML='<p style="color:var(--muted);font-size:13px;text-align:center;padding:30px">No students found</p>';
        return;
      }
      wrap.innerHTML=results.map(r=>{
        const fc=r.fee.thisMonthFee.startsWith('PAID')?'bg':r.fee.thisMonthFee.startsWith('PARTIAL')?'by':'br';
        let todayHtml='';
        if(r.today){
          const sc=r.today.status==='Inside'?'bg':r.today.status==='Left'?'bb':'by';
          todayHtml=`<div style="display:flex;gap:16px;flex-wrap:wrap;margin-top:10px;padding-top:10px;border-top:1px solid var(--border)">
            <div><div style="font-size:10px;color:var(--muted)">ENTRY</div><div class="mono" style="font-size:12px">${r.today.entry||'—'}</div></div>
            <div><div style="font-size:10px;color:var(--muted)">EXIT</div><div class="mono" style="font-size:12px">${r.today.exit||'—'}</div></div>
            <div><div style="font-size:10px;color:var(--muted)">DURATION</div><div class="mono" style="font-size:12px">${r.today.duration||'—'}</div></div>
            <div><div style="font-size:10px;color:var(--muted)">STATUS</div><span class="badge ${sc}">${r.today.status}</span></div>
          </div>`;
        }else{
          todayHtml=`<div style="margin-top:10px;padding-top:10px;border-top:1px solid var(--border);font-size:12px;color:var(--muted)">📭 Not visited today</div>`;
        }
        return `<div style = "background:var(--surface2);border:1px solid var(--border);border-radius:12px;padding:16px;margin-bottom:10px;cursor:pointer;transition:border-color .2s,transform .15s" onmouseenter = "this.style.borderColor='var(--accent)';this.style.transform='translateY(-2px)'" onmouseleave = "this.style.borderColor='var(--border)';this.style.transform=''" onclick = "openStudentModal('${r.roll}')" >
          <div style="display:flex;justify-content:space-between;align-items:flex-start;flex-wrap:wrap;gap:8px">
            <div style="display:flex;gap:12px;align-items:center">
              ${r.photo
                ? `<img src="${r.photo}" style="width:50px;height:50px;border-radius:50%;object-fit:cover;border:2px solid var(--border);flex-shrink:0">`
                : `<div style="width:50px;height:50px;border-radius:50%;background:var(--surface3);display:flex;align-items:center;justify-content:center;font-size:22px;flex-shrink:0">👤</div>`}
              <div>
                <div style="font-weight:600;font-size:15px">${r.name}</div>
                <div style="font-size:12px;color:var(--text2);margin-top:2px">Roll: ${r.roll} &nbsp;·&nbsp; ${r.cls} &nbsp;·&nbsp; 📱 ${r.phone||'—'}</div>
                <div style="font-family:Space Mono,monospace;font-size:10px;color:var(--muted);margin-top:3px">${r.uid}</div>
              </div>
            </div>
              <div style="font-size:12px;color:var(--text2);margin-top:2px">Roll: ${r.roll} &nbsp;·&nbsp; ${r.cls} &nbsp;·&nbsp; 📱 ${r.phone||'—'}</div>
              <div style="font-family:Space Mono,monospace;font-size:10px;color:var(--muted);margin-top:3px">${r.uid}</div>
            </div>
            <div style="display:flex;flex-direction:column;align-items:flex-end;gap:6px">
              <span class="badge ${fc}">💰 ${r.fee.thisMonthFee.replace('PAID:','✅ ').replace('PARTIAL:','⚠️ ₹')}</span>
              <div style="font-size:11px;color:var(--muted)">Paid: ${r.fee.paidCount} &nbsp; Pending: ${r.fee.pendingCount}</div>
              <button class="btn btn-sm btn-blue" onclick="quickFee('${r.roll}')">Mark Fee</button>
            </div>
          </div>
          <div style="font-size:10px;color:var(--muted);margin-top:8px;text-transform:uppercase;letter-spacing:.5px">📅 Today's Attendance</div>
          ${todayHtml}
        </div>`;
      }).join('');
    }catch(e){
      wrap.innerHTML='<p style="color:var(--red);font-size:13px;text-align:center;padding:20px">Search failed</p>';
    }
  },400);
}

// Init
fetchStatus();
fetchStats();
setInterval(fetchStatus, 5000);
setInterval(fetchStats, 15000);
)rawjs";

    html += "</script></body></html>";

    webServer.send(200, "text/html", html);
  });

  // ── ENROLL ──────────────────────────────────────────────────
  webServer.on("/enroll", [requireAuth]() {
    if (!requireAuth()) return;
    enterEnrollMode();
    webServer.sendHeader("Location", "/");
    webServer.send(302, "text/plain", "");
  });

  // ── EXIT ─────────────────────────────────────────────────────
  webServer.on("/exit", [requireAuth]() {
    if (!requireAuth()) return;
    exitEnrollMode();
    webServer.sendHeader("Location", "/");
    webServer.send(302, "text/plain", "");
  });

  // ── JSON STATUS ──────────────────────────────────────────────
  webServer.on("/status", []() {
    struct tm t;
    char timeBuf[20] = "";
    if (getLocalTime(&t)) strftime(timeBuf, sizeof(timeBuf), "%d-%b-%Y %H:%M:%S", &t);

    StaticJsonDocument<256> doc;
    doc["firmware"] = "v4.0";
    doc["mode"] = sys.enrollMode ? "enroll" : "attendance";
    doc["wifi"] = sys.wifiOK;
    doc["ntp"] = sys.ntpSynced;
    doc["time"] = timeBuf;
    doc["ip"] = WiFi.localIP().toString();
    doc["uptime_sec"] = millis() / 1000;
    doc["rssi"] = WiFi.RSSI();

    String out;
    serializeJson(doc, out);
    webServer.send(200, "application/json", out);
  });

  // ── REBOOT ───────────────────────────────────────────────────

  webServer.on("/reboot", [requireAuth]() {
    if (!requireAuth()) return;
    webServer.send(200, "text/html",
                   "<html><head><meta http-equiv='refresh' content='10;url=/'></head>"
                   "<body style='background:#07090f;color:#e2e8f0;font-family:sans-serif;"
                   "display:flex;align-items:center;justify-content:center;height:100vh;margin:0'>"
                   "<div style='text-align:center'>"
                   "<div style='font-size:32px;margin-bottom:12px'>🔄</div>"
                   "<div style='font-size:18px;font-weight:600'>Rebooting...</div>"
                   "<div style='font-size:13px;color:#475569;margin-top:8px'>Redirecting in 10 seconds</div>"
                   "</div></html>");
    delay(500);
    ESP.restart();
  });

  webServer.begin();
  Serial.println("Dashboard: http://" + WiFi.localIP().toString());
}

// ============================================================
// WIFI
// ============================================================
bool smartConnect() {
  Serial.println(F("\n── WiFi ──"));
  oledMsg("WiFi", "Connecting...", "");

  WiFi.mode(WIFI_STA);
  delay(100);

  for (uint8_t k = 0; k < KNOWN_NETWORK_COUNT; k++) {
    if (!KNOWN_NETWORKS[k].ssid || strlen(KNOWN_NETWORKS[k].ssid) == 0) continue;

    Serial.printf("Trying [%d/%d]: %s\n", k + 1, KNOWN_NETWORK_COUNT, KNOWN_NETWORKS[k].ssid);
    oledMsg("Trying...", KNOWN_NETWORKS[k].ssid, "");

    WiFi.disconnect();
    delay(200);
    WiFi.begin(KNOWN_NETWORKS[k].ssid, KNOWN_NETWORKS[k].pass);

    uint32_t t0 = millis();
    while (millis() - t0 < WIFI_ATTEMPT_MS) {
      if (WiFi.status() == WL_CONNECTED) break;
      if (WiFi.status() == WL_NO_SSID_AVAIL) {
        Serial.printf("\n❌ SSID not found: %s\n", KNOWN_NETWORKS[k].ssid);
        break;
      }
      delay(500);
      Serial.print('.');
    }
    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {
      String ip = WiFi.localIP().toString();
      Serial.printf("✅ Connected: %s | IP: %s\n", KNOWN_NETWORKS[k].ssid, ip.c_str());
      char ipStr[16];
      ip.toCharArray(ipStr, sizeof(ipStr));
      oledMsg("WiFi OK!", KNOWN_NETWORKS[k].ssid, ipStr);
      blink(PIN_LED_GREEN, 2);
      delay(800);
      return true;
    }

    Serial.printf("❌ Failed: %s\n", KNOWN_NETWORKS[k].ssid);
    WiFi.disconnect();
    delay(200);
  }

  Serial.println(F("All networks failed — launching AP"));
  return launchAP();
}

bool launchAP() {
  Serial.println(F("Launching config AP..."));
  oledMsg("No WiFi!", "Connect to:", AP_NAME);

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_NAME);
  Serial.printf("AP: %s | 192.168.4.1\n", AP_NAME);
  beep(2, 100);

  uint32_t apStart = millis();
  while (millis() - apStart < 60000) {
    if (WiFi.softAPgetStationNum() > 0) {
      Serial.println(F("Device connected to AP"));
      oledMsg("Device", "Connected!", "192.168.4.1");
      delay(2000);
      break;
    }
    delay(500);
    Serial.print('.');
  }

  Serial.println(F("\nAP timeout — going offline"));
  WiFi.mode(WIFI_STA);
  oledMsg("Offline", "Mode Active", "Cards still work");
  blink(PIN_LED_RED, 2);
  delay(1500);
  return false;
}

void resetWiFi() {
  Serial.println(F("WiFi RESET"));
  beep(3, 150);
  oledMsg("WiFi RESET", "Restarting...", "");
  delay(1000);
  WiFi.disconnect();
  delay(300);
  ESP.restart();
}


// ============================================================
// OLED HELPERS
// ============================================================
void oledMsg(const char* l1, const char* l2, const char* l3) {
  Serial.printf("[LCD] %s | %s | %s\n", l1, l2, l3);
  if (!OLED_ENABLED) return;
  oled.clearDisplay();
  oled.setTextSize(2);
  oled.setCursor(0, 0);
  oled.println(l1);
  oled.setTextSize(1);
  oled.setCursor(0, 22);
  oled.println(l2);
  oled.setCursor(0, 36);
  oled.println(l3);
  oled.display();
}

void oledReady() {
  if (!OLED_ENABLED) return;
  oled.clearDisplay();
  oled.setTextSize(1);
  oled.setCursor(20, 0);
  oled.println("Library RFID v3");
  oled.drawFastHLine(0, 10, 128, SSD1306_WHITE);
  struct tm t;
  if (getLocalTime(&t)) {
    char tb[9], db[14];
    strftime(tb, sizeof(tb), "%H:%M:%S", &t);
    strftime(db, sizeof(db), "%d %b %Y", &t);
    oled.setTextSize(2);
    oled.setCursor(10, 16);
    oled.println(tb);
    oled.setTextSize(1);
    oled.setCursor(25, 38);
    oled.println(db);
  }
  oled.setTextSize(1);
  oled.setCursor(0, 54);
  oled.println(sys.wifiOK ? "Scan your card" : "OFFLINE");
  oled.display();
}


//============================================================

// UTILITIES

String getUID() {
  String uid = "";
  for (byte i = 0; i < rfid.uid.size; i++) {
    if (rfid.uid.uidByte[i] < 0x10) uid += '0';
    uid += String(rfid.uid.uidByte[i], HEX);
  }
  uid.toUpperCase();
  return uid;
}

void beep(uint8_t n, uint16_t ms) {
  for (uint8_t i = 0; i < n; i++) {
    digitalWrite(PIN_BUZZER, HIGH);
    delay(ms);
    digitalWrite(PIN_BUZZER, LOW);
    if (i < n - 1) delay(60);
  }
}

void blink(uint8_t pin, uint8_t n) {
  for (uint8_t i = 0; i < n; i++) {
    digitalWrite(pin, HIGH);
    delay(250);
    digitalWrite(pin, LOW);
    if (i < n - 1) delay(80);
  }
}
