/*
  3DCRAFT Pocket  v4.1  (Trainable + Animated)  |  M5StickS3 (ESP32-S3-N8R8)
  Library: M5Unified
  A trainable pocket robot: rules engine WHEN <trigger> -> DO <action>,
  train hand gestures on the IMU, configure from the Wi-Fi web panel.
  A round robot roams the screen and tumbles. Side button opens a menu.
  Buttons:  A = pet (happy) / menu-select   B = open menu / menu-next
*/

#include <M5Unified.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>

#define USE_AP   true
#define AP_SSID  "3DCRAFT-Pocket"
#define AP_PASS  "12345678"
#define STA_SSID "YOUR_WIFI"
#define STA_PASS "YOUR_PASS"

WebServer server(80);
M5Canvas canvas(&M5.Display);
Preferences prefs;

int W, H;
String ipStr = "";
String devName = "POCKET";

enum Trig { T_G1, T_G2, T_G3, T_CLAP, T_SHAKE, T_TILTL, T_TILTR, N_TRIG };
enum Act  { A_NONE, A_BEEP, A_HAPPY, A_ALERT, A_SLEEP, A_MSG, N_ACT };
int    rule[N_TRIG] = { A_HAPPY, A_BEEP, A_ALERT, A_BEEP, A_ALERT, A_NONE, A_NONE };
String msgText[N_TRIG];
unsigned long lastFire[N_TRIG] = {0};

#define GN   3
#define GLEN 24
float gTempl[GN][GLEN * 6];
bool  gTrained[GN] = { false, false, false };
int   sens = 5;

float axv = 0, ayv = 0, azv = 1, gxv = 0, gyv = 0, gzv = 0;
int   soundLvl = 0;
bool  motion = false;
float lastMag = 1.0;

enum Cap { CAP_NONE, CAP_TRAIN, CAP_RECOG };
int  capMode = CAP_NONE, capG = -1, capIdx = 0;
float capBuf[GLEN * 6];
unsigned long lastCapTick = 0, recogCooldown = 0;

enum Expr { E_IDLE, E_HAPPY, E_ALERT, E_SLEEP };
int  expr = E_IDLE;
unsigned long exprUntil = 0, nextBlink = 0, blinkEnd = 0;
String screenMsg = "";
unsigned long msgUntil = 0;

// robot motion
float rx = 67, ry = 70, vx = 1.5, vy = 1.2, bodyAngle = 0;
bool  flipping = false;
unsigned long nextFlip = 0;
#define RROB 26
#define PLAY_TOP 24
#define PLAY_BOT 140

// menu
bool menuOpen = false;
int  menuSel = 0;
const char* menuItems[] = { "Theme", "Brightness", "Screen Off", "Restart", "Close" };
const int MENU_N = 5;
bool screenOn = true;
int  brightVal = 120;

uint16_t themes[] = { 0x07FF, 0xFD20, 0x2FEC, 0xFB56, 0xBD9F };
const int THEME_N = 5;
int themeIdx = 0;

#define C_BG 0x0000
#define C_PANEL 0x10A2
#define C_TEXT 0xFFFF
#define C_DIM 0x8410

const char* actName[] = { "(none)", "Beep", "Happy", "Alert", "Sleep", "Message" };

// ---------- audio ----------
int16_t meterBuf[1600];
void micOn() { if (!M5.Mic.isEnabled()) { M5.Speaker.end(); M5.Mic.begin(); } }
int sampleSound() {
  micOn();
  if (!M5.Mic.record(meterBuf, 1600, 16000)) return soundLvl;
  while (M5.Mic.isRecording()) delay(1);
  long s = 0; for (int i = 0; i < 1600; i++) { int v = meterBuf[i]; if (v < 0) v = -v; s += v; }
  int l = (s / 1600) / 60; return l > 100 ? 100 : l;
}
void beepN(int n) {
  M5.Mic.end(); M5.Speaker.begin();
  for (int i = 0; i < n; i++) { M5.Speaker.tone(4000, 120); delay(170); }
  M5.Speaker.end(); micOn();
}

// ---------- persistence ----------
void saveAll() {
  prefs.putBytes("rule", rule, sizeof(rule));
  prefs.putInt("sens", sens);
  prefs.putInt("theme", themeIdx);
  prefs.putString("name", devName);
  prefs.putBytes("gt", gTrained, sizeof(gTrained));
  for (int g = 0; g < GN; g++) prefs.putBytes(("g" + String(g)).c_str(), gTempl[g], sizeof(gTempl[g]));
  for (int t = 0; t < N_TRIG; t++) prefs.putString(("m" + String(t)).c_str(), msgText[t]);
}
void loadAll() {
  if (prefs.getBytesLength("rule") == sizeof(rule)) prefs.getBytes("rule", rule, sizeof(rule));
  sens = prefs.getInt("sens", 5);
  themeIdx = prefs.getInt("theme", 0);
  devName = prefs.getString("name", "POCKET");
  if (prefs.getBytesLength("gt") == sizeof(gTrained)) prefs.getBytes("gt", gTrained, sizeof(gTrained));
  for (int g = 0; g < GN; g++)
    if (prefs.getBytesLength(("g" + String(g)).c_str()) == (int)sizeof(gTempl[g]))
      prefs.getBytes(("g" + String(g)).c_str(), gTempl[g], sizeof(gTempl[g]));
  for (int t = 0; t < N_TRIG; t++) msgText[t] = prefs.getString(("m" + String(t)).c_str(), "");
}

// ---------- actions ----------
void doAction(int a, int t) {
  switch (a) {
    case A_BEEP:  beepN(2); break;
    case A_HAPPY: expr = E_HAPPY; exprUntil = millis() + 1500; beepN(1); break;
    case A_ALERT: expr = E_ALERT; exprUntil = millis() + 1500; beepN(3); break;
    case A_SLEEP: expr = E_SLEEP; exprUntil = millis() + 2500; break;
    case A_MSG:   screenMsg = msgText[t].length() ? msgText[t] : "Hello"; msgUntil = millis() + 2500; break;
    default: break;
  }
}
void fireTrigger(int t) {
  unsigned long now = millis();
  if (now - lastFire[t] < 1200) return;
  lastFire[t] = now;
  if (rule[t] != A_NONE) doAction(rule[t], t);
}

// ---------- gestures ----------
float gestDist(int g) {
  float s = 0; for (int i = 0; i < GLEN * 6; i++) { float d = capBuf[i] - gTempl[g][i]; s += d * d; } return s;
}
void finishCapture() {
  if (capMode == CAP_TRAIN) {
    for (int i = 0; i < GLEN * 6; i++) gTempl[capG][i] = capBuf[i];
    gTrained[capG] = true; saveAll();
    screenMsg = "Gesture " + String(capG + 1) + " saved"; msgUntil = millis() + 1800;
    expr = E_HAPPY; exprUntil = millis() + 1500;
  } else if (capMode == CAP_RECOG) {
    int best = -1; float bd = 1e18;
    for (int g = 0; g < GN; g++) if (gTrained[g]) { float d = gestDist(g); if (d < bd) { bd = d; best = g; } }
    float thr = 60.0 + sens * 40.0;
    if (best >= 0 && bd < thr) fireTrigger((Trig)best);
    recogCooldown = millis() + 900;
  }
  capMode = CAP_NONE; capG = -1; capIdx = 0;
}
void capTick() {
  int b = capIdx * 6;
  capBuf[b + 0] = axv; capBuf[b + 1] = ayv; capBuf[b + 2] = azv;
  capBuf[b + 3] = gxv / 100.0; capBuf[b + 4] = gyv / 100.0; capBuf[b + 5] = gzv / 100.0;
  capIdx++;
  if (capIdx >= GLEN) finishCapture();
}

// ---------- drawing helpers ----------
void rot(float cx, float cy, float dx, float dy, float a, int &ox, int &oy) {
  float s = sin(a), c = cos(a);
  ox = (int)(cx + dx * c - dy * s);
  oy = (int)(cy + dx * s + dy * c);
}

void drawRobot(uint16_t ac) {
  unsigned long now = millis();
  if (now > nextBlink) { blinkEnd = now + 130; nextBlink = now + 2600 + (now % 1800); }
  bool blink = now < blinkEnd && expr == E_IDLE && !flipping;
  int cx = (int)rx, cy = (int)ry;

  // body
  canvas.fillCircle(cx, cy, RROB, C_PANEL);
  canvas.drawCircle(cx, cy, RROB, ac);
  canvas.drawCircle(cx, cy, RROB - 1, ac);

  // antenna
  int a1x, a1y, a2x, a2y;
  rot(rx, ry, 0, -RROB, bodyAngle, a1x, a1y);
  rot(rx, ry, 0, -RROB - 9, bodyAngle, a2x, a2y);
  canvas.drawLine(a1x, a1y, a2x, a2y, C_DIM);
  canvas.fillCircle(a2x, a2y, 4 + soundLvl / 25, ac);

  // eyes
  for (int s = -1; s <= 1; s += 2) {
    int ex, ey; rot(rx, ry, s * 11, -4, bodyAngle, ex, ey);
    if (expr == E_SLEEP || blink) {
      int l1x, l1y, l2x, l2y;
      rot(rx, ry, s * 11 - 6, -4, bodyAngle, l1x, l1y);
      rot(rx, ry, s * 11 + 6, -4, bodyAngle, l2x, l2y);
      canvas.drawLine(l1x, l1y, l2x, l2y, ac);
    } else if (expr == E_ALERT) {
      canvas.drawCircle(ex, ey, 7, 0xFFFF);
      canvas.fillCircle(ex, ey, 3, 0xFFFF);
    } else {
      canvas.fillCircle(ex, ey, 6, 0xFFFF);
      int px = flipping ? 0 : constrain((int)(ayv * 4), -3, 3);
      int py = flipping ? 0 : constrain((int)(axv * 4), -3, 3);
      canvas.fillCircle(ex + px, ey + py, 3, 0x0000);
    }
  }

  // mouth
  if (expr == E_HAPPY) {
    int m1x, m1y, m2x, m2y, m3x, m3y;
    rot(rx, ry, -9, 11, bodyAngle, m1x, m1y);
    rot(rx, ry, 0, 17, bodyAngle, m2x, m2y);
    rot(rx, ry, 9, 11, bodyAngle, m3x, m3y);
    canvas.drawLine(m1x, m1y, m2x, m2y, ac);
    canvas.drawLine(m2x, m2y, m3x, m3y, ac);
  } else {
    int mx, my; rot(rx, ry, 0, 13, bodyAngle, mx, my);
    canvas.fillCircle(mx, my, 2 + soundLvl / 30, ac);
  }
}

void moveTick() {
  unsigned long now = millis();
  if (nextFlip == 0) nextFlip = now + 7000;
  rx += vx; ry += vy;
  bool bounced = false;
  if (rx < RROB + 2)        { rx = RROB + 2;        vx = -vx; bounced = true; }
  if (rx > W - RROB - 2)    { rx = W - RROB - 2;    vx = -vx; bounced = true; }
  if (ry < PLAY_TOP + RROB) { ry = PLAY_TOP + RROB; vy = -vy; bounced = true; }
  if (ry > PLAY_BOT - RROB) { ry = PLAY_BOT - RROB; vy = -vy; bounced = true; }
  if (bounced && !flipping && (now % 10 < 4)) { flipping = true; bodyAngle = 0; }
  if (now > nextFlip && !flipping) { flipping = true; bodyAngle = 0; nextFlip = now + 7000 + (now % 5000); }
  if (flipping) { bodyAngle += 0.38; if (bodyAngle >= TWO_PI) { bodyAngle = 0; flipping = false; } }
  else { bodyAngle = sin(now / 400.0) * 0.08; }
}

// ---------- screens ----------
void drawTopBar(uint16_t ac) {
  canvas.fillRect(0, 0, W, 16, 0x0841);
  canvas.setTextSize(1);
  canvas.setTextColor(ac); canvas.setCursor(3, 4); canvas.print(USE_AP ? "AP" : "WiFi");
  canvas.setTextColor(C_TEXT); canvas.setCursor(W - 30, 4); canvas.printf("%d%%", M5.Power.getBatteryLevel());
}

void drawMenu(uint16_t ac) {
  canvas.fillScreen(C_BG);
  drawTopBar(ac);
  canvas.setTextColor(ac); canvas.setTextSize(2);
  canvas.setCursor(10, 24); canvas.print("MENU");
  canvas.setTextSize(1);
  for (int i = 0; i < MENU_N; i++) {
    int y = 56 + i * 24;
    if (i == menuSel) { canvas.fillRoundRect(6, y - 3, W - 12, 20, 5, 0x18E3); canvas.setTextColor(ac, 0x18E3); }
    else canvas.setTextColor(C_TEXT, C_BG);
    canvas.setCursor(16, y + 2); canvas.print(menuItems[i]);
  }
  canvas.setTextColor(C_DIM, C_BG);
  canvas.setCursor(6, H - 12); canvas.print("B:next  A:select");
  canvas.pushSprite(0, 0);
}

void drawScene(uint16_t ac) {
  if (expr != E_IDLE && millis() > exprUntil) expr = E_IDLE;
  moveTick();
  canvas.fillScreen(C_BG);
  drawTopBar(ac);
  canvas.drawRect(0, PLAY_TOP, W, PLAY_BOT - PLAY_TOP, 0x18E3);
  drawRobot(ac);

  if (millis() < msgUntil) {
    canvas.setTextColor(ac); canvas.setTextSize(1);
    int mw = screenMsg.length() * 6; canvas.setCursor((W - mw) / 2, PLAY_BOT + 6); canvas.print(screenMsg);
  } else {
    canvas.setTextColor(ac); canvas.setTextSize(2);
    int nw = devName.length() * 12; canvas.setCursor((W - nw) / 2, PLAY_BOT + 4); canvas.print(devName);
  }

  canvas.setTextColor(C_DIM); canvas.setTextSize(1);
  canvas.setCursor(6, 172); canvas.print("SND");
  canvas.drawRect(34, 172, W - 40, 8, C_DIM);
  canvas.fillRect(34, 172, (W - 40) * soundLvl / 100, 8, ac);
  canvas.setCursor(6, 188); canvas.print("Trained:");
  for (int g = 0; g < GN; g++) canvas.fillCircle(62 + g * 14, 192, 4, gTrained[g] ? 0x2FEC : 0x2104);

  canvas.setTextColor(C_DIM);
  canvas.setCursor(6, H - 24); canvas.print(ipStr);
  canvas.setCursor(6, H - 12); canvas.print("B:menu  A:pet");
  canvas.pushSprite(0, 0);
}

void renderFrame() {
  uint16_t ac = themes[themeIdx];
  if (menuOpen) drawMenu(ac);
  else drawScene(ac);
}

// ---------- web ----------
const char PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="ar" dir="rtl"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Pocket Robot</title>
<style>
 body{background:#0b0f14;color:#e8edf2;font-family:system-ui,Arial;margin:0;padding:16px}
 h1{color:#ffb020;font-size:20px;margin:0 0 4px}
 .sub{color:#8aa;font-size:12px;margin-bottom:14px}
 .card{background:#121a22;border:1px solid #1e2a35;border-radius:12px;padding:14px;margin-bottom:12px}
 .rule{display:flex;gap:8px;align-items:center;margin:6px 0}
 .rule b{flex:1;font-size:13px;color:#cde}
 select,input{padding:9px;border-radius:8px;border:1px solid #2a3a46;background:#0e151c;color:#fff}
 select{flex:1}
 button{background:#1b6ef3;color:#fff;border:0;border-radius:10px;padding:12px;font-size:15px;width:100%;margin-top:8px}
 button.g{background:#7a3df0;margin-top:6px}
 .trow{display:flex;gap:8px;align-items:center;margin:6px 0}
 .trow b{flex:1}
 .dot{width:12px;height:12px;border-radius:50%;display:inline-block;background:#333}
 .on{background:#2eea66}
 input[type=range]{width:100%}
</style></head><body>
<h1>🤖 Pocket Robot</h1>
<div class="sub">درّب جهازك: لمن يصير شي ← ينفّذ تصرّف</div>

<div class="card">
  <b>تدريب الحركات</b>
  <div class="sub">اضغط درّب، وحرّك الجهاز بيدك بالحركة اللي تريدها (ثانية وحدة)</div>
  <div id="gest"></div>
</div>

<div class="card">
  <b>القواعد</b>
  <div id="rules"></div>
  <div class="trow"><b>حساسية التعرف</b><span id="sv"></span></div>
  <input type="range" min="1" max="10" id="sens" oninput="document.getElementById('sv').textContent=this.value">
  <button onclick="save()">💾 حفظ القواعد</button>
</div>

<div class="card">
  <input id="nm" placeholder="اسم الجهاز" maxlength="10">
  <button onclick="saveName()">حفظ الاسم</button>
  <button class="g" onclick="fetch('/beep')">🔊 صفير تجريبي</button>
</div>

<script>
const TR=["حركة 1","حركة 2","حركة 3","تصفيق/صوت","هز","ميل يسار","ميل يمين"];
const AC=["(بدون)","صفير","فرحان","تنبيه","نوم","رسالة"];
let st={};
async function load(){st=await(await fetch('/status')).json();build();}
function build(){
 let g='';for(let i=0;i<3;i++){g+=`<div class="trow"><b>حركة ${i+1}</b><span class="dot ${st.gt[i]?'on':''}"></span><button class="g" style="width:auto;padding:8px 14px;margin:0" onclick="train(${i})">درّب</button></div>`;}
 document.getElementById('gest').innerHTML=g;
 let r='';for(let t=0;t<7;t++){let o=AC.map((a,i)=>`<option value="${i}" ${st.rule[t]==i?'selected':''}>${a}</option>`).join('');
  r+=`<div class="rule"><b>${TR[t]}</b><select id="r${t}">${o}</select></div>`;
  r+=`<input id="m${t}" placeholder="نص الرسالة (اختياري)" value="${st.msg[t]||''}" style="width:100%;box-sizing:border-box;margin-bottom:4px">`;}
 document.getElementById('rules').innerHTML=r;
 document.getElementById('sens').value=st.sens;document.getElementById('sv').textContent=st.sens;
 document.getElementById('nm').value=st.name;
}
function train(i){fetch('/train?g='+i);alert('حرّك الجهاز بالحركة الآن (ثانية)');setTimeout(load,1800);}
function save(){let q='sens='+document.getElementById('sens').value;
 for(let t=0;t<7;t++){q+='&r'+t+'='+document.getElementById('r'+t).value+'&m'+t+'='+encodeURIComponent(document.getElementById('m'+t).value);}
 fetch('/setrules?'+q).then(()=>alert('انحفظ ✔'));}
function saveName(){fetch('/set?name='+encodeURIComponent(document.getElementById('nm').value||'POCKET'));}
load();
</script>
</body></html>
)HTML";

void handleRoot() { server.send_P(200, "text/html", PAGE); }
void handleStatus() {
  String j = "{";
  j += "\"name\":\"" + devName + "\",\"sens\":" + String(sens) + ",";
  j += "\"rule\":[";  for (int t = 0; t < N_TRIG; t++) { j += String(rule[t]); if (t < N_TRIG - 1) j += ","; } j += "],";
  j += "\"gt\":[";    for (int g = 0; g < GN; g++) { j += gTrained[g] ? "1" : "0"; if (g < GN - 1) j += ","; } j += "],";
  j += "\"msg\":[";   for (int t = 0; t < N_TRIG; t++) { j += "\"" + msgText[t] + "\""; if (t < N_TRIG - 1) j += ","; } j += "]}";
  server.send(200, "application/json", j);
}
void handleBeep() { beepN(2); server.send(200, "text/plain", "ok"); }
void handleTrain() {
  int g = server.arg("g").toInt();
  if (g >= 0 && g < GN) { capMode = CAP_TRAIN; capG = g; capIdx = 0; }
  server.send(200, "text/plain", "ok");
}
void handleSetRules() {
  if (server.hasArg("sens")) sens = constrain(server.arg("sens").toInt(), 1, 10);
  for (int t = 0; t < N_TRIG; t++) {
    if (server.hasArg("r" + String(t))) rule[t] = constrain(server.arg("r" + String(t)).toInt(), 0, N_ACT - 1);
    if (server.hasArg("m" + String(t))) msgText[t] = server.arg("m" + String(t)).substring(0, 20);
  }
  saveAll();
  server.send(200, "text/plain", "ok");
}
void handleSet() {
  if (server.hasArg("name")) { String n = server.arg("name"); n.trim(); if (n.length()) devName = n.substring(0, 10); saveAll(); }
  server.send(200, "text/plain", "ok");
}

// ---------- setup / loop ----------
void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(0);
  M5.Display.setBrightness(brightVal);
  W = M5.Display.width(); H = M5.Display.height();
  canvas.setColorDepth(16); canvas.createSprite(W, H);
  M5.Imu.begin();
  prefs.begin("pocket", false);
  loadAll();

  if (USE_AP) { WiFi.mode(WIFI_AP); WiFi.softAP(AP_SSID, AP_PASS); ipStr = WiFi.softAPIP().toString(); }
  else {
    WiFi.mode(WIFI_STA); WiFi.begin(STA_SSID, STA_PASS);
    unsigned long dl = millis() + 12000;
    while (WiFi.status() != WL_CONNECTED && millis() < dl) delay(200);
    ipStr = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : "no wifi";
  }
  server.on("/", handleRoot);
  server.on("/status", handleStatus);
  server.on("/train", handleTrain);
  server.on("/setrules", handleSetRules);
  server.on("/set", handleSet);
  server.on("/beep", handleBeep);
  server.begin();
  micOn();
}

unsigned long lastSense = 0, lastFrame = 0;

void menuActivate() {
  switch (menuSel) {
    case 0: themeIdx = (themeIdx + 1) % THEME_N; saveAll(); break;              // Theme
    case 1: brightVal = (brightVal == 60) ? 120 : (brightVal == 120) ? 200 : 60;
            M5.Display.setBrightness(brightVal); break;                          // Brightness
    case 2: screenOn = false; M5.Display.setBrightness(0); menuOpen = false; break; // Screen Off
    case 3: ESP.restart(); break;                                               // Restart
    case 4: menuOpen = false; break;                                            // Close
  }
}

void loop() {
  M5.update();
  server.handleClient();

  // buttons
  if (!screenOn) {
    if (M5.BtnA.wasClicked() || M5.BtnB.wasClicked()) { screenOn = true; M5.Display.setBrightness(brightVal); }
  } else if (menuOpen) {
    if (M5.BtnB.wasClicked()) menuSel = (menuSel + 1) % MENU_N;
    if (M5.BtnA.wasClicked()) menuActivate();
  } else {
    if (M5.BtnB.wasClicked()) { menuOpen = true; menuSel = 0; }
    if (M5.BtnA.wasClicked()) { expr = E_HAPPY; exprUntil = millis() + 1500; }
  }

  // fast IMU tick (gestures + triggers)
  if (millis() - lastCapTick > 40) {
    lastCapTick = millis();
    M5.Imu.update();
    auto d = M5.Imu.getImuData();
    axv = d.accel.x; ayv = d.accel.y; azv = d.accel.z;
    gxv = d.gyro.x;  gyv = d.gyro.y;  gzv = d.gyro.z;
    float mag = sqrt(axv * axv + ayv * ayv + azv * azv);
    float dev = fabs(mag - lastMag);
    motion = (dev > 0.12);
    lastMag = mag;
    if (capMode != CAP_NONE) capTick();
    else if (millis() > recogCooldown) {
      bool anyG = gTrained[0] || gTrained[1] || gTrained[2];
      if (anyG && dev > 0.35) { capMode = CAP_RECOG; capIdx = 0; }
      else {
        if (dev > 0.9) fireTrigger(T_SHAKE);
        float roll = atan2(ayv, azv) * 57.3;
        if (roll > 55)  fireTrigger(T_TILTR);
        if (roll < -55) fireTrigger(T_TILTL);
      }
    }
  }

  // sound tick
  if (millis() - lastSense > 350) {
    lastSense = millis();
    soundLvl = sampleSound();
    if (soundLvl > 75) fireTrigger(T_CLAP);
  }

  // render
  if (screenOn && millis() - lastFrame > 55) { lastFrame = millis(); renderFrame(); }
  delay(2);
}
