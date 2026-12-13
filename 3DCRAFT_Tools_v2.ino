
/*
  3DCRAFT Pocket  v3.1   |  M5StickS3 (ESP32-S3-N8R8)
  Library: M5Unified
  Animated pocket robot + phone web control panel.
  Live mic listen, sensors, speaker, themes, custom name.
  Buttons:  A = next theme    B(hold) = restart
*/

#include <M5Unified.h>
#include <WiFi.h>
#include <WebServer.h>

// ===== Wi-Fi mode =====
#define USE_AP      true
#define AP_SSID     "3DCRAFT-Pocket"
#define AP_PASS     "12345678"
#define STA_SSID    "YOUR_WIFI"
#define STA_PASS    "YOUR_PASS"

#define SAMPLE_RATE    16000
#define LISTEN_SECS    1
#define LISTEN_SAMPLES (SAMPLE_RATE * LISTEN_SECS)
#define METER_SAMPLES  1600

WebServer server(80);
M5Canvas canvas(&M5.Display);
int16_t* recBuf = nullptr;
int16_t  meterBuf[METER_SAMPLES];

int W, H;
bool screenOn = true;
unsigned long lastSense = 0, lastFrame = 0, nextBlink = 0, blinkEnd = 0;

float axv = 0, ayv = 0, azv = 1, gxv = 0, gyv = 0, gzv = 0;
int   soundLvl = 0;
bool  motion = false;
float lastMag = 1.0;
String ipStr = "";
String devName = "POCKET";

// themes: accent colors
uint16_t themes[] = { 0x07FF, 0xFD20, 0x2FEC, 0xFB56, 0xBD9F };
const int THEME_N = 5;
int themeIdx = 0;

#define C_BG    0x0000
#define C_PANEL 0x10A2
#define C_TEXT  0xFFFF
#define C_DIM   0x8410

// ---------- audio ----------
void micOn() { if (!M5.Mic.isEnabled()) { M5.Speaker.end(); M5.Mic.begin(); } }

int sampleSound() {
  micOn();
  if (!M5.Mic.record(meterBuf, METER_SAMPLES, SAMPLE_RATE)) return soundLvl;
  while (M5.Mic.isRecording()) delay(1);
  long sum = 0;
  for (int i = 0; i < METER_SAMPLES; i++) { int v = meterBuf[i]; if (v < 0) v = -v; sum += v; }
  int lvl = (sum / METER_SAMPLES) / 60; if (lvl > 100) lvl = 100;
  return lvl;
}
void doBeep(int f) {
  M5.Mic.end(); M5.Speaker.begin();
  M5.Speaker.tone(f, 300); delay(350);
  M5.Speaker.end(); micOn();
}

// ---------- animated face ----------
void drawFace(int cx, int cy, uint16_t accent, int snd, bool blink) {
  // antenna
  int ballR = 4 + snd / 25;
  canvas.drawLine(cx, cy - 40, cx, cy - 52, C_DIM);
  canvas.fillCircle(cx, cy - 54, ballR, accent);
  // head
  canvas.fillRoundRect(cx - 36, cy - 36, 72, 66, 16, C_PANEL);
  canvas.drawRoundRect(cx - 36, cy - 36, 72, 66, 16, accent);
  canvas.drawRoundRect(cx - 35, cy - 35, 70, 64, 15, accent);
  // eyes (follow tilt)
  int ex = constrain((int)(ayv * 6), -4, 4);
  int ey = constrain((int)(axv * 6), -4, 4);
  for (int s = -1; s <= 1; s += 2) {
    int eyeX = cx + s * 15;
    int eyeY = cy - 6;
    canvas.fillRoundRect(eyeX - 9, eyeY - 10, 18, 20, 6, 0xFFFF);
    if (blink) {
      canvas.fillRoundRect(eyeX - 9, eyeY - 10, 18, 20, 6, C_PANEL);
      canvas.drawFastHLine(eyeX - 7, eyeY, 14, accent);
    } else {
      canvas.fillCircle(eyeX + ex, eyeY + ey, 5, 0x0000);
      canvas.fillCircle(eyeX + ex - 1, eyeY + ey - 2, 2, 0xFFFF);
    }
  }
  // cheeks
  canvas.fillCircle(cx - 24, cy + 12, 3, accent);
  canvas.fillCircle(cx + 24, cy + 12, 3, accent);
  // mouth reacts to sound
  int mh = 3 + snd / 12;
  canvas.fillRoundRect(cx - 10, cy + 14, 20, mh, 3, accent);
  // sparkles
  canvas.drawLine(cx - 52, cy - 20, cx - 46, cy - 20, accent);
  canvas.drawLine(cx - 49, cy - 23, cx - 49, cy - 17, accent);
  canvas.drawLine(cx + 46, cy - 28, cx + 52, cy - 28, accent);
  canvas.drawLine(cx + 49, cy - 31, cx + 49, cy - 25, accent);
}

void renderFrame() {
  uint16_t accent = themes[themeIdx];
  unsigned long now = millis();
  // blink scheduling
  if (now > nextBlink) { blinkEnd = now + 130; nextBlink = now + 2500 + (now % 2000); }
  bool blink = now < blinkEnd;
  int bob = (int)(sinf(now / 450.0) * 4);

  canvas.fillScreen(C_BG);
  // top status bar
  canvas.fillRect(0, 0, W, 16, 0x0841);
  canvas.setTextSize(1);
  canvas.setTextColor(accent); canvas.setCursor(3, 4); canvas.print(USE_AP ? "AP" : "WiFi");
  canvas.setTextColor(C_TEXT); canvas.setCursor(W - 30, 4);
  canvas.printf("%d%%", M5.Power.getBatteryLevel());
  canvas.fillCircle(W / 2, 8, 3, accent);

  // mascot
  drawFace(W / 2, 96 + bob, accent, soundLvl, blink);

  // name
  canvas.setTextColor(accent); canvas.setTextSize(2);
  int nw = devName.length() * 12;
  canvas.setCursor((W - nw) / 2, 150); canvas.print(devName);

  // sound bar
  canvas.setTextColor(C_DIM); canvas.setTextSize(1);
  canvas.setCursor(6, 178); canvas.print("SND");
  canvas.drawRect(34, 178, W - 40, 8, C_DIM);
  canvas.fillRect(34, 178, (W - 40) * soundLvl / 100, 8, accent);
  // motion
  canvas.setCursor(6, 194); canvas.print("MOT");
  canvas.fillCircle(44, 198, 5, motion ? 0xF800 : 0x2104);

  // hint + ip
  canvas.setTextColor(C_DIM);
  canvas.setCursor(6, H - 24); canvas.print(ipStr);
  canvas.setCursor(6, H - 12); canvas.print("A:theme  B:restart");

  canvas.pushSprite(0, 0);
}

// ---------- web page ----------
const char PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="ar" dir="rtl"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>3DCRAFT Pocket</title>
<style>
 body{background:#0b0f14;color:#e8edf2;font-family:system-ui,Arial;margin:0;padding:16px}
 h1{color:#ffb020;font-size:20px;margin:0 0 4px}
 .sub{color:#8aa;font-size:12px;margin-bottom:14px}
 .card{background:#121a22;border:1px solid #1e2a35;border-radius:12px;padding:14px;margin-bottom:12px}
 .row{display:flex;justify-content:space-between;margin:6px 0;font-size:14px}
 .lbl{color:#9ab}
 .bar{height:10px;background:#1e2a35;border-radius:6px;overflow:hidden;margin-top:6px}
 .fill{height:100%;background:#2bd576;width:0%}
 button{background:#1b6ef3;color:#fff;border:0;border-radius:10px;padding:12px 16px;font-size:15px;width:100%;margin-top:8px}
 button.alt{background:#28323c}
 input{width:100%;padding:10px;border-radius:8px;border:1px solid #2a3a46;background:#0e151c;color:#fff;margin-top:6px;box-sizing:border-box}
 .themes{display:flex;gap:8px;margin-top:8px}
 .th{flex:1;height:34px;border-radius:8px;border:2px solid #333}
 .dot{display:inline-block;width:12px;height:12px;border-radius:50%;background:#333}
 .on{background:#ff4040}
 audio{width:100%;margin-top:8px}
</style></head><body>
<h1>3DCRAFT Pocket</h1>
<div class="sub">لوحة التحكم — روبوتك بالجيب</div>

<div class="card">
  <b>الاستماع المباشر</b>
  <div class="sub">صوت المكان يوصلك عبر الواي فاي</div>
  <audio id="au" controls></audio>
  <button id="btnL" onclick="toggleListen()">▶ ابدأ الاستماع</button>
</div>

<div class="card">
  <div class="row"><span class="lbl">مستوى الصوت</span><span id="sv">0%</span></div>
  <div class="bar"><div class="fill" id="sf"></div></div>
  <div class="row" style="margin-top:10px"><span class="lbl">حركة</span><span class="dot" id="md"></span></div>
</div>

<div class="card">
  <b>الحركة (IMU)</b>
  <div class="row"><span class="lbl">Accel</span><span id="ac">-</span></div>
  <div class="row"><span class="lbl">Gyro</span><span id="gy">-</span></div>
</div>

<div class="card">
  <b>التخصيص</b>
  <input id="nm" placeholder="اسم الجهاز" maxlength="10">
  <div class="themes">
    <div class="th" style="background:#00ffff" onclick="setT(0)"></div>
    <div class="th" style="background:#ff9500" onclick="setT(1)"></div>
    <div class="th" style="background:#2eea66" onclick="setT(2)"></div>
    <div class="th" style="background:#ff6ab0" onclick="setT(3)"></div>
    <div class="th" style="background:#b06bff" onclick="setT(4)"></div>
  </div>
  <button onclick="saveName()">حفظ الاسم</button>
</div>

<div class="card">
  <div class="row"><span class="lbl">البطارية</span><span id="bat">-</span></div>
  <button class="alt" onclick="beep()">🔊 تشغيل صفير</button>
</div>

<script>
let listening=false, au=document.getElementById('au');
function toggleListen(){listening=!listening;
 document.getElementById('btnL').textContent=listening?'⏹ إيقاف':'▶ ابدأ الاستماع';
 if(listening)nextClip();}
function nextClip(){if(listening){au.src='/listen.wav?x='+Date.now();au.play().catch(()=>{});}}
au.onended=nextClip; au.onerror=()=>{if(listening)setTimeout(nextClip,600);};
function beep(){fetch('/beep');}
function setT(i){fetch('/set?theme='+i);}
function saveName(){let n=document.getElementById('nm').value||'POCKET';fetch('/set?name='+encodeURIComponent(n));}
async function tick(){try{let j=await(await fetch('/status')).json();
 document.getElementById('sv').textContent=j.snd+'%';
 document.getElementById('sf').style.width=j.snd+'%';
 document.getElementById('md').className='dot'+(j.mot?' on':'');
 document.getElementById('ac').textContent=j.ax+' / '+j.ay+' / '+j.az;
 document.getElementById('gy').textContent=j.gx+' / '+j.gy+' / '+j.gz;
 document.getElementById('bat').textContent=j.bat+'%';}catch(e){}}
setInterval(tick,600); tick();
</script>
</body></html>
)HTML";

// ---------- handlers ----------
void handleRoot() { server.send_P(200, "text/html", PAGE); }

void handleStatus() {
  char buf[220];
  snprintf(buf, sizeof(buf),
    "{\"bat\":%d,\"snd\":%d,\"mot\":%s,\"ax\":\"%.2f\",\"ay\":\"%.2f\",\"az\":\"%.2f\",\"gx\":\"%.0f\",\"gy\":\"%.0f\",\"gz\":\"%.0f\"}",
    M5.Power.getBatteryLevel(), soundLvl, motion ? "true" : "false",
    axv, ayv, azv, gxv, gyv, gzv);
  server.send(200, "application/json", buf);
}
void handleBeep() { doBeep(4000); server.send(200, "text/plain", "ok"); }
void handleSet() {
  if (server.hasArg("theme")) { int t = server.arg("theme").toInt(); if (t >= 0 && t < THEME_N) themeIdx = t; }
  if (server.hasArg("name"))  { String n = server.arg("name"); n.trim(); if (n.length()) devName = n.substring(0, 10); }
  server.send(200, "text/plain", "ok");
}
void handleListen() {
  if (!recBuf) { server.send(500, "text/plain", "no buffer"); return; }
  micOn();
  if (!M5.Mic.record(recBuf, LISTEN_SAMPLES, SAMPLE_RATE)) { server.send(500, "text/plain", "mic err"); return; }
  while (M5.Mic.isRecording()) delay(1);
  uint32_t dataBytes = LISTEN_SAMPLES * 2, fileLen = 44 + dataBytes;
  uint8_t h[44];
  memcpy(h, "RIFF", 4);
  uint32_t ck = fileLen - 8; h[4]=ck; h[5]=ck>>8; h[6]=ck>>16; h[7]=ck>>24;
  memcpy(h + 8, "WAVEfmt ", 8);
  h[16]=16; h[17]=0; h[18]=0; h[19]=0; h[20]=1; h[21]=0; h[22]=1; h[23]=0;
  uint32_t sr = SAMPLE_RATE; h[24]=sr; h[25]=sr>>8; h[26]=sr>>16; h[27]=sr>>24;
  uint32_t brate = SAMPLE_RATE * 2; h[28]=brate; h[29]=brate>>8; h[30]=brate>>16; h[31]=brate>>24;
  h[32]=2; h[33]=0; h[34]=16; h[35]=0;
  memcpy(h + 36, "data", 4);
  h[40]=dataBytes; h[41]=dataBytes>>8; h[42]=dataBytes>>16; h[43]=dataBytes>>24;
  WiFiClient client = server.client();
  client.print("HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nContent-Length: ");
  client.print(fileLen);
  client.print("\r\nConnection: close\r\n\r\n");
  client.write(h, 44);
  client.write((uint8_t*)recBuf, dataBytes);
}

// ---------- setup / loop ----------
void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(0);
  M5.Display.setBrightness(120);
  W = M5.Display.width();
  H = M5.Display.height();
  canvas.setColorDepth(16);
  canvas.createSprite(W, H);
  M5.Imu.begin();
  if (psramFound()) recBuf = (int16_t*) ps_malloc(LISTEN_SAMPLES * sizeof(int16_t));

  if (USE_AP) {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS);
    ipStr = WiFi.softAPIP().toString();
  } else {
    WiFi.mode(WIFI_STA);
    WiFi.begin(STA_SSID, STA_PASS);
    unsigned long dl = millis() + 12000;
    while (WiFi.status() != WL_CONNECTED && millis() < dl) delay(200);
    ipStr = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : "no wifi";
  }

  server.on("/", handleRoot);
  server.on("/status", handleStatus);
  server.on("/listen.wav", handleListen);
  server.on("/beep", handleBeep);
  server.on("/set", handleSet);
  server.begin();

  micOn();
}

void loop() {
  M5.update();
  server.handleClient();

  if (M5.BtnA.wasClicked()) themeIdx = (themeIdx + 1) % THEME_N;
  if (M5.BtnB.pressedFor(800)) ESP.restart();

  if (millis() - lastSense > 400) {
    lastSense = millis();
    M5.Imu.update();
    auto d = M5.Imu.getImuData();
    axv = d.accel.x; ayv = d.accel.y; azv = d.accel.z;
    gxv = d.gyro.x;  gyv = d.gyro.y;  gzv = d.gyro.z;
    float mag = sqrt(axv * axv + ayv * ayv + azv * azv);
    motion = (fabs(mag - lastMag) > 0.15);
    lastMag = mag;
    soundLvl = sampleSound();
  }

  if (screenOn && millis() - lastFrame > 40) {   // ~25 fps
    lastFrame = millis();
    renderFrame();
  }
  delay(2);
}
