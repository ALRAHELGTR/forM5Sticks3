/*
  3DCRAFT Pocket  v4.0  (Trainable)   |  M5StickS3 (ESP32-S3-N8R8)
  Library: M5Unified
  A trainable pocket robot: rules engine  WHEN <trigger> -> DO <action>.
  Train hand gestures on the IMU. Configure from the Wi-Fi web panel.
  Settings are saved in flash (survive power off).
  Buttons:  A = next theme    B(hold) = restart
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

// ---- triggers & actions ----
enum Trig { T_G1, T_G2, T_G3, T_CLAP, T_SHAKE, T_TILTL, T_TILTR, N_TRIG };
enum Act  { A_NONE, A_BEEP, A_HAPPY, A_ALERT, A_SLEEP, A_MSG, N_ACT };
int    rule[N_TRIG]  = { A_HAPPY, A_BEEP, A_ALERT, A_BEEP, A_ALERT, A_NONE, A_NONE };
String msgText[N_TRIG];
unsigned long lastFire[N_TRIG] = {0};

// ---- gestures ----
#define GN   3
#define GLEN 24          // frames per gesture (~1s @ 40ms)
float gTempl[GN][GLEN * 6];
bool  gTrained[GN] = { false, false, false };
int   sens = 5;          // 1..10 (higher = easier match)

// ---- live sensors ----
float axv = 0, ayv = 0, azv = 1, gxv = 0, gyv = 0, gzv = 0;
int   soundLvl = 0;
bool  motion = false;
float lastMag = 1.0;

// ---- capture state machine ----
enum Cap { CAP_NONE, CAP_TRAIN, CAP_RECOG };
int  capMode = CAP_NONE, capG = -1, capIdx = 0;
float capBuf[GLEN * 6];
unsigned long lastCapTick = 0, recogCooldown = 0;

// ---- expression ----
enum Expr { E_IDLE, E_HAPPY, E_ALERT, E_SLEEP };
int  expr = E_IDLE;
unsigned long exprUntil = 0, nextBlink = 0, blinkEnd = 0;
String screenMsg = "";
unsigned long msgUntil = 0;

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
  if (now - lastFire[t] < 1200) return;      // cooldown
  lastFire[t] = now;
  if (rule[t] != A_NONE) doAction(rule[t], t);
}

// ---------- gesture match ----------
float gestDist(int g) {
  float s = 0;
  for (int i = 0; i < GLEN * 6; i++) { float d = capBuf[i] - gTempl[g][i]; s += d * d; }
  return s;
}
void finishCapture() {
  if (capMode == CAP_TRAIN) {
    for (int i = 0; i < GLEN * 6; i++) gTempl[capG][i] = capBuf[i];
    gTrained[capG] = true;
    saveAll();
    screenMsg = "Gesture " + String(capG + 1) + " saved"; msgUntil = millis() + 1800;
    expr = E_HAPPY; exprUntil = millis() + 1500;
  } else if (capMode == CAP_RECOG) {
    int best = -1; float bd = 1e18;
    for (int g = 0; g < GN; g++) if (gTrained[g]) { float d = gestDist(g); if (d < bd) { bd = d; best = g; } }
    float thr = 60.0 + sens * 40.0;          // sensitivity -> threshold
    if (best >= 0 && bd < thr) fireTrigger((Trig)best);
    recogCooldown = millis() + 900;
  }
  capMode = CAP_NONE; capG = -1; capIdx = 0;
}
void capTick() {                              // one frame into capBuf
  int b = capIdx * 6;
  capBuf[b + 0] = axv; capBuf[b + 1] = ayv; capBuf[b + 2] = azv;
  capBuf[b + 3] = gxv / 100.0; capBuf[b + 4] = gyv / 100.0; capBuf[b + 5] = gzv / 100.0;
  capIdx++;
  if (capIdx >= GLEN) finishCapture();
}

// ---------- face ----------
void drawFace(int cx, int cy, uint16_t ac) {
  unsigned long now = millis();
  if (now > nextBlink) { blinkEnd = now + 130; nextBlink = now + 2600 + (now % 1800); }
  bool blink = now < blinkEnd && expr == E_IDLE;
  canvas.fillRoundRect(cx - 36, cy - 32, 72, 60, 16, C_PANEL);
  canvas.drawRoundRect(cx - 36, cy - 32, 72, 60, 16, ac);
  int ex = constrain((int)(ayv * 6), -4, 4);
  for (int s = -1; s <= 1; s += 2) {
    int eyeX = cx + s * 15, eyeY = cy - 4;
    if (expr == E_SLEEP || blink) { canvas.drawFastHLine(eyeX - 7, eyeY, 14, ac); }
    else if (expr == E_HAPPY)     { canvas.drawLine(eyeX - 7, eyeY + 3, eyeX, eyeY - 4, ac); canvas.drawLine(eyeX, eyeY - 4, eyeX + 7, eyeY + 3, ac); }
    else if (expr == E_ALERT)     { canvas.drawCircle(eyeX, eyeY, 8, 0xFFFF); canvas.fillCircle(eyeX + ex, eyeY, 3, 0xFFFF); }
    else { canvas.fillRoundRect(eyeX - 8, eyeY - 9, 16, 18, 6, 0xFFFF); canvas.fillCircle(eyeX + ex, eyeY, 4, 0); }
  }
  // mouth
  if (expr == E_HAPPY)      { canvas.drawLine(cx - 10, cy + 14, cx, cy + 20, ac); canvas.drawLine(cx, cy + 20, cx + 10, cy + 14, ac); }
  else if (expr == E_ALERT) { canvas.fillCircle(cx, cy + 16, 5, ac); }
  else if (expr == E_SLEEP) { canvas.setTextColor(ac); canvas.setCursor(cx + 20, cy - 24); canvas.print("z"); }
  else { int mh = 3 + soundLvl / 14; canvas.fillRoundRect(cx - 9, cy + 13, 18, mh, 3, ac); }
}

void renderFrame() {
  uint16_t ac = themes[themeIdx];
  if (expr != E_IDLE && millis() > exprUntil) expr = E_IDLE;
  canvas.fillScreen(C_BG);
  canvas.fillRect(0, 0, W, 16, 0x0841);
  canvas.setTextSize(1);
  canvas.setTextColor(ac); canvas.setCursor(3, 4); canvas.print(USE_AP ? "AP" : "WiFi");
  canvas.setTextColor(C_TEXT); canvas.setCursor(W - 30, 4); canvas.printf("%d%%", M5.Power.getBatteryLevel());

  if (capMode == CAP_TRAIN) {
    canvas.setTextColor(0xF800); canvas.setTextSize(2);
    canvas.setCursor(10, 70); canvas.print("REC G"); canvas.print(capG + 1);
    canvas.setTextSize(1); canvas.setTextColor(C_DIM); canvas.setCursor(10, 100); canvas.print("move device now");
    canvas.pushSprite(0, 0); return;
  }

  drawFace(W / 2, 70, ac);

  if (millis() < msgUntil) {
    canvas.setTextColor(ac); canvas.setTextSize(1);
    int mw = screenMsg.length() * 6; canvas.setCursor((W - mw) / 2, 120); canvas.print(screenMsg);
  } else {
    canvas.setTextColor(ac); canvas.setTextSize(2);
    int nw = devName.length() * 12; canvas.setCursor((W - nw) / 2, 116); canvas.print(devName);
  }

  canvas.setTextColor(C_DIM); canvas.setTextSize(1);
  canvas.setCursor(6, 150); canvas.print("SND");
  canvas.drawRect(34, 150, W - 40, 8, C_DIM);
  canvas.fillRect(34, 150, (W - 40) * soundLvl / 100, 8, ac);
  canvas.setCursor(6, 166); canvas.print("Trained:");
  for (int g = 0; g < GN; g++) canvas.fillCircle(60 + g * 14, 170, 4, gTrained[g] ? 0x2FEC : 0x2104);
  canvas.setCursor(6, 190); canvas.print("MOT");
  canvas.fillCircle(44, 194, 5, motion ? 0xF800 : 0x2104);

  canvas.setTextColor(C_DIM);
  canvas.setCursor(6, H - 24); canvas.print(ipStr);
  canvas.setCursor(6, H - 12); canvas.print("A:theme  B:restart");
  canvas.pushSprite(0, 0);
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
  M5.Display.setBrightness(120);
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

void loop() {
  M5.update();
  server.handleClient();

  if (M5.BtnA.wasClicked()) { themeIdx = (themeIdx + 1) % THEME_N; saveAll(); }
  if (M5.BtnB.pressedFor(800)) ESP.restart();

  // fast IMU tick 40ms (gesture capture + triggers)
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

    if (capMode != CAP_NONE) {
      capTick();
    } else if (millis() > recogCooldown) {
      // start gesture recognition on motion start, if any trained
      bool anyG = gTrained[0] || gTrained[1] || gTrained[2];
      if (anyG && dev > 0.35) { capMode = CAP_RECOG; capIdx = 0; }
      else {
        // non-gesture triggers
        if (dev > 0.9) fireTrigger(T_SHAKE);
        float roll = atan2(ayv, azv) * 57.3;
        if (roll > 55)  fireTrigger(T_TILTR);
        if (roll < -55) fireTrigger(T_TILTL);
      }
    }
  }

  // sound every ~350ms (+clap trigger)
  if (millis() - lastSense > 350) {
    lastSense = millis();
    soundLvl = sampleSound();
    if (soundLvl > 75) fireTrigger(T_CLAP);
  }

  // render ~15fps
  if (millis() - lastFrame > 65) { lastFrame = millis(); renderFrame(); }
  delay(2);
}
