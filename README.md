# 📚 RFID Library Attendance System

> ESP32-based RFID attendance system for libraries — with Google Sheets integration, offline support, web dashboard, and fee management.

---

## ✨ Features

| Feature | Description |
|---|---|
| 🔐 Admin Master Card | Tap a designated RFID card to toggle enroll mode |
| ⏱️ 30s Enroll Timeout | Auto-exits enroll mode after 30 seconds |
| 🔑 Token-based Serial Unlock | Enroll mode can also be triggered via serial command |
| 📶 Multi-network WiFi | Tries known networks in order; falls back to WiFiManager AP |
| ☁️ Google Sheets Backend | All attendance logged to Google Sheets via Apps Script |
| 📴 Offline Mode | Saves scans to SPIFFS when offline; auto-syncs on reconnect |
| 🕐 NTP Time Sync | Real-time clock synced to IST via multiple NTP servers |
| 🖥️ OLED Display | Shows time, student name, entry/exit status |
| 💡 LED + Buzzer Feedback | Green/Red LED and buzzer patterns for each event |
| 🌐 Web Dashboard | Built-in HTTP server at the ESP32's IP address |
| 📊 Fee Management | Track monthly fee payments per student from the dashboard |
| 🐕 Watchdog Timer | Auto-reboots ESP32 if frozen (configurable timeout) |
| 🧠 Minimal RAM Usage | Static buffers and efficient memory patterns throughout |

---

## 🛠️ Hardware Requirements

### Components
- ESP32 development board
- MFRC522 RFID reader module
- RFID cards / key fobs
- SSD1306 OLED display (128×64, I2C) — optional
- Buzzer (passive or active)
- Green LED
- Red LED
- Push button
- Resistors, jumper wires, breadboard / PCB

### Wiring

#### MFRC522 → ESP32
| MFRC522 Pin | ESP32 Pin |
|---|---|
| SDA | D5 |
| SCK | D18 |
| MOSI | D23 |
| MISO | D19 |
| RST | D4 |
| 3.3V | 3V3 |
| GND | GND |

#### OLED (I2C) → ESP32
| OLED Pin | ESP32 Pin |
|---|---|
| SDA | D21 |
| SCL | D22 |

#### Other Components
| Component | ESP32 Pin |
|---|---|
| Buzzer | D25 |
| Green LED | D26 |
| Red LED | D27 |
| Button | D32 |

---

## 📦 Libraries Required

Install via Arduino Library Manager:

| Library | Author |
|---|---|
| MFRC522 | GithubCommunity |
| ArduinoJson (v6.x) | Benoit Blanchon |
| Adafruit SSD1306 | Adafruit |
| Adafruit GFX Library | Adafruit |
| WiFiManager | tzapu |

---

## ⚙️ Configuration

Before flashing, edit the configuration section at the top of the `.ino` file:

```cpp
// Google Apps Script Web App URL
static const char SCRIPT_URL[] = "YOUR_APPS_SCRIPT_URL";

// Admin RFID Card UID — scan any card and copy its UID here
static const char ADMIN_UID[] = "YOUR_ADMIN_CARD_UID";

// Serial token to unlock enrollment via Python script
static const char SERIAL_TOKEN[] = "YOUR_SECRET_TOKEN";

// Known WiFi networks (tried in order)
static const KnownNetwork KNOWN_NETWORKS[] = {
  { "SSID-1", "Password" },
  { "SSID-2", "Password" },
};

// Web dashboard credentials
#define DASH_USER "admin"
#define DASH_PASS "YOUR_DASHBOARD_PASSWORD"
```

> ⚠️ **Never commit real credentials to a public repository.** Use placeholders or environment-level config.

---

## ☁️ Google Apps Script Setup

### Step 1 — Create the Google Sheet

1. Open [Google Sheets](https://sheets.google.com) and create a new spreadsheet
2. Note the **Spreadsheet ID** from the URL: `https://docs.google.com/spreadsheets/d/YOUR_ID_HERE/edit`
3. Paste it into `Code.gs`:
```js
const SPREADSHEET_ID = 'YOUR_SPREADSHEET_ID';
```

### Step 2 — Configure the Apps Script

Open **Extensions → Apps Script** and set these constants at the top of `Code.gs`:

```js
const SPREADSHEET_ID = 'YOUR_SPREADSHEET_ID';   // from your Sheet URL
const TIMEZONE      = 'Asia/Kolkata';            // change to your timezone
const REPORT_EMAIL  = 'your-email@gmail.com';    // daily PDF report recipient
const SEND_TIME_HOUR = 23;                       // hour to send daily report (24h)

// Fee months — extend as needed
const FEE_MONTHS = [
  'Jan 2026', 'Feb 2026', 'Mar 2026', ...
];
```

### Step 3 — Run One-Time Setup

In the Apps Script editor, run these functions **once** in order:

| Function | What it does |
|---|---|
| `setupSheets()` | Creates `Students` and `Student Fees` sheets with headers |
| `setupFeeSheet()` | Builds the fee tracking sheet and syncs students |
| `setupDailyTrigger()` | Sets up the 11 PM daily email report trigger |
| `addPhotoColumn()` | Adds the Photo column (col G) to the Students sheet |
| `authorizeDrive()` | Grants full Google Drive access for photo uploads |

### Step 4 — Deploy as Web App

1. Click **Deploy → New deployment**
2. Select type: **Web App**
3. Set **Execute as**: Me
4. Set **Who has access**: Anyone
5. Click **Deploy** and copy the Web App URL
6. Paste the URL into the firmware:
```cpp
static const char SCRIPT_URL[] = "YOUR_APPS_SCRIPT_URL";
```

### Sheet Structure

The system auto-creates and manages these sheets:

| Sheet | Purpose |
|---|---|
| `Students` | Master registry — UID, Roll, Name, Class, Phone, Enrolled On, Photo |
| `Student Fees` | Monthly fee tracking — one row per student, one column per month |
| `dd-MMM-yyyy` | Daily attendance sheet (auto-created each day, e.g. `06-Mar-2026`) |

### API Endpoints Reference

All endpoints are called via HTTP GET to your Web App URL:

| Endpoint | Description |
|---|---|
| `?uid=XXXX` | Attendance scan — auto detects Entry / Exit / Re-entry |
| `?uid=XXXX&mode=enroll` | Enroll a new RFID card |
| `?action=dashboard` | Live stats: today's visitors, inside count, fee summary, recent activity |
| `?action=students` | Full student list with current month fee status and photo URLs |
| `?action=fees` | Complete fee sheet — all students × all months |
| `?action=markfee&roll=101&month=Mar 2026&status=PAID&receipt=REC001&amount=500` | Record a fee payment |
| `?action=feestatus&roll=101` | Fee history for one student |
| `?action=search&q=John` | Search by name, roll, UID, class, or phone |
| `?action=uploadphoto` | Upload student photo to Google Drive (POST) |

### Fee Status Values

| Value | Meaning |
|---|---|
| `PENDING` | Fee not yet paid |
| `PAID` | Paid (no receipt) |
| `PAID:REC001` | Paid with receipt number |
| `PARTIAL:250` | Partial payment of ₹250 |

### Daily Email Report

At `SEND_TIME_HOUR` (default 11 PM), the system automatically emails a PDF of the day's attendance sheet to `REPORT_EMAIL` and optionally `REPORT_EMAIL2`. Set up the trigger by running `setupDailyTrigger()` once.

---

## 🚀 Getting Started

1. **Clone / download** this repository
2. **Install libraries** listed above via Arduino Library Manager
3. **Edit configuration** section in the `.ino` file
4. **Set up Google Apps Script** and paste the Web App URL
5. **Flash** to your ESP32 via Arduino IDE
6. **Open Serial Monitor** at 115200 baud — look for `##READY##`
7. **Open browser** at the ESP32's IP address to access the dashboard

---

## 🌐 Web Dashboard

Access the dashboard by navigating to `http://<ESP32-IP>` in your browser (login required).

### Dashboard Tabs

| Tab | Description |
|---|---|
| 📊 Dashboard | Live stats — visitors today, inside now, fee summary, recent activity |
| 👥 Students | Searchable student cards with fee status and photo |
| 💰 Fee Management | Record and view monthly fee payments per student |
| ⚙️ System | Device info, WiFi status, NTP sync, controls |
| 🔍 Search | Global search across all students |

### Dashboard Endpoints

| URL | Action |
|---|---|
| `/` | Main dashboard |
| `/enroll` | Enter enroll mode |
| `/exit` | Exit enroll mode |
| `/reboot` | Reboot ESP32 |
| `/status` | JSON status response |

---

## 📟 Serial Commands

Connect via any serial terminal at **115200 baud**:

| Command | Description |
|---|---|
| `UNLOCK:<token>` | Unlock enroll mode using the secret token |
| `DONE` | Exit enroll mode |
| `PING` | Health check — responds `##PONG##` |
| `STATUS` | Returns current mode, WiFi, NTP status |
| `REBOOT` | Restart the ESP32 |

---

## 🔄 System Flow

```
Card Scanned
     │
     ├─ Admin Card? ──► Toggle Enroll Mode (30s window)
     │
     ├─ Enroll Mode ON?
     │       └─ POST uid&mode=enroll → Apps Script
     │               ├─ New card  → Added to Students sheet + Fee sheet
     │               └─ Known card → "Already registered"
     │
     └─ Attendance Mode
             ├─ WiFi OK? ──► HTTP GET → Apps Script → Google Sheets
             │                   └─ Parse JSON response
             │                       ├─ No row today    → Entry logged (green)
             │                       ├─ Row, no exit    → Exit logged + duration (blue)
             │                       ├─ Row, re-entered → Exit logged (blue)
             │                       └─ Row, has exit   → Re-entry logged (yellow)
             └─ Offline ──► Save UID + timestamp to SPIFFS (/q.txt)
                                 └─ Auto-sync all queued records on WiFi reconnect
```

---

## 📴 Offline Mode

When WiFi is unavailable, scans are saved locally to SPIFFS (`/q.txt`) with a timestamp. On reconnection, the system automatically syncs all queued records to Google Sheets in order.

---

## 🔐 Security Notes

- Change `DASH_PASS` and `SERIAL_TOKEN` to strong, unique values before deploying
- The admin RFID card UID should be kept secret — treat it like a physical master key
- Do not expose the ESP32 web dashboard to the public internet without additional security
- The Apps Script Web App URL is effectively a public API — anyone with the URL can query it; keep it private
- **Student photos are stored in Google Drive with "Anyone with link" visibility** — this is required for the dashboard to display them, but be aware photos are accessible to anyone who obtains a file link. Inform students accordingly before deploying in production
- Restrict `REPORT_EMAIL` to a monitored inbox; the daily PDF contains student attendance data

---

## 🗂️ Project Structure

```
rfid-library-attendance/
├── rfid_attendance.ino       # ESP32 firmware — RFID, WiFi, OLED, web dashboard
├── README.md                 # This file
└── apps-script/
    └── Code.gs               # Google Apps Script backend
                              #   ├── doGet / doPost entry points
                              #   ├── handleScan — entry / exit / re-entry logic
                              #   ├── handleEnroll — new card registration
                              #   ├── getDashboardStats — live stats API
                              #   ├── getStudentList — student cards API
                              #   ├── getFeeSheet / markFee — fee management API
                              #   ├── searchStudent — global search API
                              #   ├── uploadStudentPhoto — Google Drive photo upload
                              #   ├── emailDailyReport — automated PDF email
                              #   └── setupSheets / setupFeeSheet — one-time setup
```

---

## 📸 Screenshots

> _Add photos of your hardware setup, OLED display in action, and the web dashboard here._

---

## 🤝 Contributing

Pull requests are welcome! For major changes, please open an issue first to discuss what you'd like to change.

---

## 📄 License

MIT License — free to use, modify, and distribute with attribution.

---

## 👤 Author

Built for real-world use at a community library.  
Feel free to adapt it for schools, labs, co-working spaces, or any access-tracking use case.

> ⭐ If this helped you, consider starring the repo!