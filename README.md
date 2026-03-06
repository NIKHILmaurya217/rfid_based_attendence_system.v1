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

1. Open [Google Sheets](https://sheets.google.com) and create a new spreadsheet with two sheets:
   - `Attendance` — daily entry/exit log
   - `Students` — student registry with UID, name, roll, class, phone, fee columns

2. Go to **Extensions → Apps Script** and paste your Apps Script backend code.

3. Deploy as a **Web App**:
   - Execute as: **Me**
   - Who has access: **Anyone**

4. Copy the deployment URL and paste it into `SCRIPT_URL` in the firmware.

### Expected Apps Script Actions (query parameters)

| Parameter | Description |
|---|---|
| `?uid=XXXX` | Mark attendance (entry or exit) |
| `?uid=XXXX&mode=enroll` | Enroll a new card |
| `?action=dashboard` | Fetch today's stats for web dashboard |
| `?action=students` | Fetch all registered students |
| `?action=fees` | Fetch fee data for all students |
| `?action=markfee` | Record a fee payment |
| `?action=search&q=...` | Search students by name, roll, UID |
| `?action=uploadphoto` | Upload student photo to Google Drive |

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
     ├─ Admin Card? ──► Toggle Enroll Mode
     │
     ├─ Enroll Mode ON?
     │       └─ Send uid&mode=enroll → Google Sheets
     │
     └─ Attendance Mode
             ├─ WiFi OK? ──► HTTP GET → Google Sheets
             │                   └─ Parse JSON response
             │                       ├─ Entry logged
             │                       └─ Exit + duration logged
             └─ Offline ──► Save to SPIFFS
                                 └─ Auto-sync when WiFi returns
```

---

## 📴 Offline Mode

When WiFi is unavailable, scans are saved locally to SPIFFS (`/q.txt`) with a timestamp. On reconnection, the system automatically syncs all queued records to Google Sheets in order.

---

## 🔐 Security Notes

- Change `DASH_PASS` and `SERIAL_TOKEN` to strong, unique values
- Do not expose the ESP32's web dashboard to the public internet without additional security
- Restrict your Apps Script to known UIDs if your environment is sensitive
- The admin card UID should be kept secret — treat it like a physical key

---

## 🗂️ Project Structure

```
rfid-library-attendance/
├── rfid_attendance.ino       # Main firmware
├── README.md                 # This file
└── apps-script/
    └── Code.gs               # Google Apps Script backend (add separately)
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
