/*
  3DCRAFT Tools  v2.0   |  M5StickS3 (ESP32-S3-N8R8)
  Libraries: M5Unified , IRremoteESP8266
  Pins (from device label): IR_TX G46 | KEY1 G11 | KEY2 G12
  Controls:  A (front/KEY1)=Select/Action   B (side/KEY2)=Next/Back
*/

#include <M5Unified.h>
#include <WiFi.h>
#include <IRremoteESP8266.h>
#include <IRsend.h>

// ====== EDIT THESE for Net Test ======
#define WIFI_SSID  "YOUR_WIFI"
#define WIFI_PASS  "YOUR_PASS"
// =====================================

#define IR_TX_PIN 46
IRsend irsend(IR_TX_PIN);

#define FW_NAME "3DCRAFT"
#define FW_SUB  "Tools v2.0"

#define C_BG 0x0000
#define C_TITLE 0xFD20
#define C_TEXT 0xFFFF
#define C_DIM 0x8410
#define C_SEL 0x07FF
#define C_GOOD 0x07E0
#define C_WARN 0xFFE0
#define C_BAD 0xF800

enum AppState { S_MENU, S_WIFI, S_WATCH, S_NETTEST, S_IR, S_IMU, S_LEVEL, S_TIMER, S_REC, S_INFO };
AppState state = S_MENU;

const char* menuItems[] = {
  "WiFi Scan", "Net Watch", "Net Test", "IR Remote",
  "Motion IMU", "Level", "Timer", "Recorder", "Sys Info"
};
const int MENU_N = 9;
int menuSel = 0;

#define REC_RATE 16000
#define REC_SECS 4
#define REC_SAMPLES (REC_RATE * REC_SECS)
int16_t* recBuf = nullptr;

int W, H;
unsigned long lastTick = 0;

String watchSSID = "";
int watchEnc = -1;
bool watchSet = false;

int irSel = 0;
const char* irNames[] = { "TV Samsung", "TV LG", "TV Sony", "TV NEC" };
const int IR_N = 4;

int   tMin = 5;
bool  tRun = false;
long  tEndMs = 0;
long  tRemain = 0;

// ---------- helpers ----------
const char* secLabel(int e) {
  switch (e) {
    case WIFI_AUTH_OPEN: return "OPEN";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/2";
    case WIFI_AUTH_WPA3_PSK: return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/3";
    default: return "SEC";
  }
}
int secRating(int e) {
  switch (e) {
    case WIFI_AUTH_OPEN: return 0;
    case WIFI_AUTH_WEP: return 1;
    case WIFI_AUTH_WPA_PSK: return 2;
    case WIFI_AUTH_WPA2_PSK:
    case WIFI_AUTH_WPA_WPA2_PSK: return 3;
    case WIFI_AUTH_WPA3_PSK:
    case WIFI_AUTH_WPA2_WPA3_PSK: return 4;
    default: return 3;
  }
}
uint16_t secColor(int e) {
  int r = secRating(e);
  if (r <= 1) return C_BAD;
  if (r == 2) return C_WARN;
  return C_GOOD;
}

void header(const char* t) {
  M5.Display.fillRect(0, 0, W, 18, 0x2104);
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(C_TITLE, 0x2104);
  M5.Display.setCursor(3, 5);
  M5.Display.print(t);
  char bs[8];
  sprintf(bs, "%d%%", M5.Power.getBatteryLevel());
  M5.Display.setTextColor(C_TEXT, 0x2104);
  M5.Display.setCursor(W - 28, 5);
  M5.Display.print(bs);
}

// ---------- splash ----------
void splash() {
  M5.Display.fillScreen(C_BG);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(C_TITLE);
  M5.Display.setCursor(8, 70);
  M5.Display.print(FW_NAME);
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(C_SEL);
  M5.Display.setCursor(30, 95);
  M5.Display.print(FW_SUB);
  M5.Display.fillCircle(W / 2, 140, 18, 0x045F);
  M5.Display.fillTriangle(W / 2 + 16, 140, W / 2 + 34, 128, W / 2 + 34, 152, 0x045F);
  M5.Display.fillCircle(W / 2 - 6, 135, 2, C_BG);
  delay(1500);
}

// ---------- menu ----------
void drawMenu() {
  M5.Display.fillScreen(C_BG);
  header(FW_NAME);
  for (int i = 0; i < MENU_N; i++) {
    int y = 22 + i * 21;
    if (i == menuSel) {
      M5.Display.fillRoundRect(4, y - 2, W - 8, 18, 4, 0x18E3);
      M5.Display.setTextColor(C_SEL, 0x18E3);
    } else {
      M5.Display.setTextColor(C_TEXT, C_BG);
    }
    M5.Display.setTextSize(1);
    M5.Display.setCursor(12, y + 3);
    M5.Display.print(menuItems[i]);
  }
  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.setCursor(6, H - 12);
  M5.Display.print("B:next  A:open");
}

// ---------- WiFi scan ----------
void doWifiScan() {
  M5.Display.fillScreen(C_BG); header("WiFi Scan");
  M5.Display.setTextColor(C_TEXT, C_BG);
  M5.Display.setCursor(6, 40); M5.Display.print("Scanning...");
  WiFi.mode(WIFI_STA); WiFi.disconnect(); delay(100);
  int n = WiFi.scanNetworks();
  M5.Display.fillScreen(C_BG); header("WiFi Scan");
  if (n <= 0) {
    M5.Display.setTextColor(C_WARN, C_BG);
    M5.Display.setCursor(6, 40); M5.Display.print("No networks");
  } else {
    int show = n < 9 ? n : 9;
    for (int i = 0; i < show; i++) {
      int y = 24 + i * 22;
      int enc = WiFi.encryptionType(i);
      String ss = WiFi.SSID(i);
      if (ss.length() == 0) ss = "<hidden>";
      if (ss.length() > 14) ss = ss.substring(0, 14);
      M5.Display.setTextSize(1);
      M5.Display.setTextColor(C_TEXT, C_BG);
      M5.Display.setCursor(4, y); M5.Display.print(ss);
      M5.Display.setTextColor(secColor(enc), C_BG);
      M5.Display.setCursor(4, y + 9);
      M5.Display.printf("%ddB ch%d %s", WiFi.RSSI(i), WiFi.channel(i), secLabel(enc));
    }
  }
  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.setCursor(6, H - 12); M5.Display.print("A:rescan B:back");
  WiFi.scanDelete();
}

// ---------- Net Watch ----------
void pickWatch() {
  WiFi.mode(WIFI_STA); WiFi.disconnect(); delay(100);
  int n = WiFi.scanNetworks();
  int best = -1, bestR = -999;
  for (int i = 0; i < n; i++)
    if (WiFi.SSID(i).length() > 0 && WiFi.RSSI(i) > bestR) { bestR = WiFi.RSSI(i); best = i; }
  if (best >= 0) { watchSSID = WiFi.SSID(best); watchEnc = WiFi.encryptionType(best); watchSet = true; }
  WiFi.scanDelete();
}
void doWatch(bool repick) {
  if (repick || !watchSet) {
    M5.Display.fillScreen(C_BG); header("Net Watch");
    M5.Display.setTextColor(C_TEXT, C_BG);
    M5.Display.setCursor(6, 40); M5.Display.print("Picking network...");
    pickWatch();
  }
  WiFi.mode(WIFI_STA); WiFi.disconnect(); delay(80);
  int n = WiFi.scanNetworks();
  int count = 0, bestR = -999, curEnc = watchEnc, ch = 0;
  for (int i = 0; i < n; i++)
    if (WiFi.SSID(i) == watchSSID) {
      count++;
      if (WiFi.RSSI(i) > bestR) { bestR = WiFi.RSSI(i); curEnc = WiFi.encryptionType(i); ch = WiFi.channel(i); }
    }
  WiFi.scanDelete();
  M5.Display.fillScreen(C_BG); header("Net Watch");
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(C_SEL, C_BG); M5.Display.setCursor(6, 26); M5.Display.print("Target:");
  M5.Display.setTextColor(C_TEXT, C_BG); M5.Display.setCursor(6, 38);
  String s = watchSSID; if (s.length() > 18) s = s.substring(0, 18);
  M5.Display.print(s.length() ? s : "(none)");
  if (!watchSet) {
    M5.Display.setTextColor(C_WARN, C_BG); M5.Display.setCursor(6, 60); M5.Display.print("No network found");
  } else {
    M5.Display.setTextColor(C_TEXT, C_BG);
    M5.Display.setCursor(6, 60); M5.Display.printf("Signal: %d dB", bestR > -999 ? bestR : 0);
    M5.Display.setCursor(6, 74); M5.Display.printf("Channel: %d", ch);
    M5.Display.setTextColor(secColor(curEnc), C_BG);
    M5.Display.setCursor(6, 88); M5.Display.printf("Sec: %s", secLabel(curEnc));
    int r = secRating(curEnc);
    const char* v = r >= 4 ? "Very good" : r == 3 ? "Good" : r == 2 ? "Medium" : r == 1 ? "Bad" : "Horrible";
    M5.Display.setCursor(6, 102); M5.Display.printf("Rating: %s", v);
    int y = 126; bool alert = false;
    if (bestR <= -900) { M5.Display.setTextColor(C_WARN, C_BG); M5.Display.setCursor(6, y); M5.Display.print("! Target not seen"); y += 14; alert = true; }
    if (count > 1) { M5.Display.setTextColor(C_BAD, C_BG); M5.Display.setCursor(6, y); M5.Display.print("!! DUPLICATE SSID"); y += 14; alert = true; }
    if (curEnc != watchEnc && bestR > -900) { M5.Display.setTextColor(C_BAD, C_BG); M5.Display.setCursor(6, y); M5.Display.print("!! SECURITY CHANGED"); y += 14; alert = true; }
    if (!alert) { M5.Display.setTextColor(C_GOOD, C_BG); M5.Display.setCursor(6, y); M5.Display.print("Status: OK"); }
  }
  M5.Display.setTextColor(C_DIM, C_BG); M5.Display.setCursor(6, H - 12); M5.Display.print("A:repick B:back");
}

// ---------- Net Test ----------
void doNetTest() {
  M5.Display.fillScreen(C_BG); header("Net Test");
  M5.Display.setTextColor(C_TEXT, C_BG); M5.Display.setTextSize(1);
  M5.Display.setCursor(6, 30); M5.Display.print("Connecting WiFi...");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long dl = millis() + 9000;
  while (WiFi.status() != WL_CONNECTED && millis() < dl) {
    M5.update();
    if (M5.BtnB.wasClicked()) return;
    delay(150);
  }
  M5.Display.fillScreen(C_BG); header("Net Test");
  if (WiFi.status() != WL_CONNECTED) {
    M5.Display.setTextColor(C_BAD, C_BG);
    M5.Display.setCursor(6, 40); M5.Display.print("WiFi FAILED");
    M5.Display.setTextColor(C_DIM, C_BG);
    M5.Display.setCursor(6, 56); M5.Display.print("Check SSID/PASS");
  } else {
    M5.Display.setTextColor(C_GOOD, C_BG);
    M5.Display.setCursor(6, 26); M5.Display.print("WiFi: Connected");
    M5.Display.setTextColor(C_TEXT, C_BG);
    M5.Display.setCursor(6, 40); M5.Display.print("IP: " + WiFi.localIP().toString());
    M5.Display.setCursor(6, 54); M5.Display.print("GW: " + WiFi.gatewayIP().toString());
    M5.Display.setCursor(6, 68); M5.Display.printf("RSSI: %d dB", WiFi.RSSI());
    M5.Display.setCursor(6, 86); M5.Display.print("Testing net...");
    WiFiClient c;
    unsigned long t0 = millis();
    bool ok = c.connect(IPAddress(8, 8, 8, 8), 53);
    long ms = millis() - t0;
    c.stop();
    M5.Display.fillRect(0, 86, W, 14, C_BG);
    if (ok) {
      M5.Display.setTextColor(C_GOOD, C_BG);
      M5.Display.setCursor(6, 86); M5.Display.printf("Internet OK %ldms", ms);
    } else {
      M5.Display.setTextColor(C_BAD, C_BG);
      M5.Display.setCursor(6, 86); M5.Display.print("No internet");
    }
  }
  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.setCursor(6, H - 12); M5.Display.print("A:retest B:back");
}

// ---------- IR Remote ----------
void drawIR() {
  M5.Display.fillScreen(C_BG); header("IR Remote");
  M5.Display.setTextColor(C_TEXT, C_BG); M5.Display.setTextSize(1);
  M5.Display.setCursor(6, 40); M5.Display.print("Device:");
  M5.Display.setTextColor(C_SEL, C_BG); M5.Display.setTextSize(2);
  M5.Display.setCursor(6, 58); M5.Display.print(irNames[irSel]);
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.setCursor(6, 100); M5.Display.print("Point at TV, >30cm");
  M5.Display.setCursor(6, H - 24); M5.Display.print("short B: next dev");
  M5.Display.setCursor(6, H - 12); M5.Display.print("A:SEND  B(hold):back");
}
void irSend() {
  M5.Display.fillRect(0, 118, W, 20, C_BG);
  M5.Display.setTextColor(C_WARN, C_BG);
  M5.Display.setCursor(6, 120); M5.Display.print("Sending...");
  switch (irSel) {
    case 0: irsend.sendSamsung(0xE0E040BF, 32); break;
    case 1: irsend.sendNEC(0x20DF10EF, 32); break;
    case 2: for (int i = 0; i < 3; i++) { irsend.sendSony(0xA90, 12); delay(40); } break;
    case 3: irsend.sendNEC(0x00FF02FD, 32); break;
  }
  delay(150);
  M5.Display.fillRect(0, 118, W, 20, C_BG);
  M5.Display.setTextColor(C_GOOD, C_BG);
  M5.Display.setCursor(6, 120); M5.Display.print("Sent!");
}

// ---------- IMU ----------
void doIMU() {
  M5.Display.fillScreen(C_BG); header("Motion IMU");
  M5.Imu.update();
  auto d = M5.Imu.getImuData();
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(C_SEL, C_BG); M5.Display.setCursor(6, 28); M5.Display.print("Accel (g)");
  M5.Display.setTextColor(C_TEXT, C_BG);
  M5.Display.setCursor(6, 42); M5.Display.printf("X:%+.2f", d.accel.x);
  M5.Display.setCursor(6, 54); M5.Display.printf("Y:%+.2f", d.accel.y);
  M5.Display.setCursor(6, 66); M5.Display.printf("Z:%+.2f", d.accel.z);
  M5.Display.setTextColor(C_SEL, C_BG); M5.Display.setCursor(6, 86); M5.Display.print("Gyro (dps)");
  M5.Display.setTextColor(C_TEXT, C_BG);
  M5.Display.setCursor(6, 100); M5.Display.printf("X:%+.1f", d.gyro.x);
  M5.Display.setCursor(6, 112); M5.Display.printf("Y:%+.1f", d.gyro.y);
  M5.Display.setCursor(6, 124); M5.Display.printf("Z:%+.1f", d.gyro.z);
  M5.Display.setTextColor(C_DIM, C_BG); M5.Display.setCursor(6, H - 12); M5.Display.print("B:back");
}

// ---------- Level ----------
void doLevel() {
  M5.Display.fillScreen(C_BG); header("Level");
  M5.Imu.update();
  auto d = M5.Imu.getImuData();
  float roll  = atan2(d.accel.y, d.accel.z) * 57.2958;
  float pitch = atan2(-d.accel.x, sqrt(d.accel.y * d.accel.y + d.accel.z * d.accel.z)) * 57.2958;
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(C_TEXT, C_BG);
  M5.Display.setCursor(6, 26); M5.Display.printf("Pitch: %+.1f", pitch);
  M5.Display.setCursor(6, 40); M5.Display.printf("Roll : %+.1f", roll);
  int cx = W / 2, cy = 150, R = 46;
  M5.Display.drawCircle(cx, cy, R, C_DIM);
  M5.Display.drawCircle(cx, cy, 6, C_DIM);
  M5.Display.drawFastHLine(cx - R, cy, 2 * R, 0x4208);
  M5.Display.drawFastVLine(cx, cy - R, 2 * R, 0x4208);
  int bx = constrain(cx + (int)(d.accel.x * R), cx - R, cx + R);
  int by = constrain(cy + (int)(d.accel.y * R), cy - R, cy + R);
  bool flat = (fabs(pitch) < 2 && fabs(roll) < 2);
  M5.Display.fillCircle(bx, by, 7, flat ? C_GOOD : C_WARN);
  M5.Display.setTextColor(flat ? C_GOOD : C_DIM, C_BG);
  M5.Display.setCursor(6, 210); M5.Display.print(flat ? "LEVEL" : "");
  M5.Display.setTextColor(C_DIM, C_BG); M5.Display.setCursor(6, H - 12); M5.Display.print("B:back");
}

// ---------- Timer ----------
void drawTimer() {
  M5.Display.fillScreen(C_BG); header("Timer");
  M5.Display.setTextSize(1);
  if (!tRun) {
    M5.Display.setTextColor(C_TEXT, C_BG);
    M5.Display.setCursor(6, 40); M5.Display.print("Set minutes:");
    M5.Display.setTextColor(C_SEL, C_BG); M5.Display.setTextSize(4);
    char b[8]; sprintf(b, "%02d", tMin);
    M5.Display.setCursor(35, 80); M5.Display.print(b);
    M5.Display.setTextSize(1);
    M5.Display.setTextColor(C_DIM, C_BG);
    M5.Display.setCursor(6, H - 12); M5.Display.print("A:start B:+1min");
  } else {
    long rem = tRemain; if (rem < 0) rem = 0;
    int mm = rem / 60, ss = rem % 60;
    M5.Display.setTextColor(rem <= 10 ? C_BAD : C_GOOD, C_BG);
    M5.Display.setTextSize(4);
    char b[8]; sprintf(b, "%02d:%02d", mm, ss);
    M5.Display.setCursor(6, 90); M5.Display.print(b);
    M5.Display.setTextSize(1);
    M5.Display.setTextColor(C_DIM, C_BG);
    M5.Display.setCursor(6, H - 12); M5.Display.print("A:stop  B:back");
  }
}
void timerBeep() {
  M5.Speaker.begin();
  for (int i = 0; i < 4; i++) { M5.Speaker.tone(4000, 180); delay(260); }
}

// ---------- Recorder ----------
void drawRecIdle() {
  M5.Display.fillScreen(C_BG); header("Recorder");
  M5.Display.setTextSize(1); M5.Display.setTextColor(C_TEXT, C_BG);
  M5.Display.setCursor(6, 50); M5.Display.printf("Record %ds then", REC_SECS);
  M5.Display.setCursor(6, 64); M5.Display.print("auto playback");
  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.setCursor(6, H - 12); M5.Display.print("A:record B:back");
}
void doRecord() {
  if (!recBuf) {
    M5.Display.fillScreen(C_BG); header("Recorder");
    M5.Display.setTextColor(C_BAD, C_BG); M5.Display.setCursor(6, 50); M5.Display.print("No PSRAM buffer"); return;
  }
  M5.Speaker.end(); M5.Mic.begin();
  M5.Display.fillScreen(C_BG); header("Recorder");
  M5.Display.setTextSize(2); M5.Display.setTextColor(C_BAD, C_BG);
  M5.Display.setCursor(20, 90); M5.Display.print("REC...");
  M5.Mic.record(recBuf, REC_SAMPLES, REC_RATE);
  while (M5.Mic.isRecording()) delay(10);
  M5.Mic.end(); M5.Speaker.begin();
  M5.Display.fillScreen(C_BG); header("Recorder");
  M5.Display.setTextSize(2); M5.Display.setTextColor(C_GOOD, C_BG);
  M5.Display.setCursor(10, 90); M5.Display.print("PLAY...");
  M5.Speaker.playRaw(recBuf, REC_SAMPLES, REC_RATE);
  while (M5.Speaker.isPlaying()) delay(10);
  M5.Display.setTextSize(1); drawRecIdle();
}

// ---------- System Info ----------
void doInfo() {
  M5.Display.fillScreen(C_BG); header("Sys Info");
  M5.Display.setTextSize(1); M5.Display.setTextColor(C_TEXT, C_BG);
  int y = 26, dy = 13;
  M5.Display.setCursor(4, y); M5.Display.printf("Chip: %s", ESP.getChipModel()); y += dy;
  M5.Display.setCursor(4, y); M5.Display.printf("Cores: %d", ESP.getChipCores()); y += dy;
  M5.Display.setCursor(4, y); M5.Display.printf("CPU: %dMHz", getCpuFrequencyMhz()); y += dy;
  M5.Display.setCursor(4, y); M5.Display.printf("Flash: %dMB", ESP.getFlashChipSize() / 1048576); y += dy;
  M5.Display.setCursor(4, y); M5.Display.printf("PSRAM: %dKB", ESP.getPsramSize() / 1024); y += dy;
  M5.Display.setCursor(4, y); M5.Display.printf("Heap: %dKB", ESP.getFreeHeap() / 1024); y += dy;
  uint8_t mac[6]; WiFi.macAddress(mac);
  M5.Display.setCursor(4, y); M5.Display.printf("MAC:%02X%02X%02X", mac[0], mac[1], mac[2]); y += dy;
  M5.Display.setCursor(4, y); M5.Display.printf("    %02X%02X%02X", mac[3], mac[4], mac[5]); y += dy;
  M5.Display.setCursor(4, y); M5.Display.printf("Batt: %d%%", M5.Power.getBatteryLevel()); y += dy;
  M5.Display.setTextColor(C_DIM, C_BG); M5.Display.setCursor(6, H - 12); M5.Display.print("B:back");
}

// ---------- setup / loop ----------
void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(0);
  M5.Display.setBrightness(120);
  W = M5.Display.width();
  H = M5.Display.height();
  if (psramFound()) recBuf = (int16_t*) ps_malloc(REC_SAMPLES * sizeof(int16_t));
  M5.Imu.begin();
  irsend.begin();
  splash();
  drawMenu();
}

void loop() {
  M5.update();

  if (state == S_MENU) {
    if (M5.BtnB.wasClicked()) { menuSel = (menuSel + 1) % MENU_N; drawMenu(); }
    if (M5.BtnA.wasClicked()) {
      switch (menuSel) {
        case 0: state = S_WIFI;    doWifiScan(); break;
        case 1: state = S_WATCH;   doWatch(true); lastTick = millis(); break;
        case 2: state = S_NETTEST; doNetTest(); break;
        case 3: state = S_IR;      M5.Power.setExtOutput(true); drawIR(); break;
        case 4: state = S_IMU;     doIMU(); lastTick = millis(); break;
        case 5: state = S_LEVEL;   doLevel(); lastTick = millis(); break;
        case 6: state = S_TIMER;   tRun = false; drawTimer(); break;
        case 7: state = S_REC;     drawRecIdle(); break;
        case 8: state = S_INFO;    doInfo(); break;
      }
    }
    delay(5);
    return;
  }

  // ---- inside a tool ----
  bool back = false;
  if (state == S_IR || state == S_TIMER) {
    if (M5.BtnB.pressedFor(600)) back = true;        // these use short-B internally
  } else {
    if (M5.BtnB.wasClicked()) back = true;
  }
  if (back) {
    if (state == S_IR) M5.Power.setExtOutput(false);
    if (state == S_NETTEST) WiFi.disconnect(true);
    state = S_MENU; WiFi.scanDelete(); drawMenu();
    delay(5); return;
  }

  switch (state) {
    case S_WIFI:    if (M5.BtnA.wasClicked()) doWifiScan(); break;
    case S_WATCH:
      if (M5.BtnA.wasClicked()) { doWatch(true); lastTick = millis(); }
      else if (millis() - lastTick > 4000) { doWatch(false); lastTick = millis(); }
      break;
    case S_NETTEST: if (M5.BtnA.wasClicked()) doNetTest(); break;
    case S_IR:
      if (M5.BtnA.wasClicked()) irSend();
      if (M5.BtnB.wasClicked()) { irSel = (irSel + 1) % IR_N; drawIR(); }
      break;
    case S_IMU:   if (millis() - lastTick > 150) { doIMU(); lastTick = millis(); } break;
    case S_LEVEL: if (millis() - lastTick > 120) { doLevel(); lastTick = millis(); } break;
    case S_TIMER:
      if (!tRun) {
        if (M5.BtnB.wasClicked()) { tMin = tMin % 60 + 1; drawTimer(); }
        if (M5.BtnA.wasClicked()) { tRun = true; tEndMs = millis() + (long)tMin * 60000L; drawTimer(); lastTick = 0; }
      } else {
        if (M5.BtnA.wasClicked()) { tRun = false; drawTimer(); }
        else {
          tRemain = (tEndMs - (long)millis()) / 1000;
          if (tRemain <= 0) { tRun = false; drawTimer(); timerBeep(); drawTimer(); }
          else if (millis() - lastTick > 300) { drawTimer(); lastTick = millis(); }
        }
      }
      break;
    case S_REC:   if (M5.BtnA.wasClicked()) doRecord(); break;
    default: break;
  }
  delay(5);
}
