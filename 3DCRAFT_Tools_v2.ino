/*
  3DCRAFT Pocket  v3.0   |  M5StickS3 (ESP32-S3-N8R8)
  Library: M5Unified
  A pocket smart device: creates its own Wi-Fi, serves an Arabic
  control panel to your phone. Live mic listen, sensors, speaker.
  Device buttons:  A = screen on/off    B = restart
*/

#include <M5Unified.h>
#include <WiFi.h>
#include <WebServer.h>

// ===== Wi-Fi mode =====
// true  = device makes its own hotspot (works anywhere, no router)
// false = device joins your home/office Wi-Fi (same network as phone)
#define USE_AP      true
#define AP_SSID     "3DCRAFT-Pocket"
#define AP_PASS     "12345678"          // min 8 chars
#define STA_SSID    "YOUR_WIFI"
#define STA_PASS    "YOUR_PASS"

#define SAMPLE_RATE   16000
#define LISTEN_SECS   1
#define LISTEN_SAMPLES (SAMPLE_RATE * LISTEN_SECS)
#define METER_SAMPLES  1600            // 0.1s for the level meter

WebServer server(80);
int16_t* recBuf = nullptr;             // listen buffer (PSRAM)
int16_t  meterBuf[METER_SAMPLES];

int W, H;
bool screenOn = true;
unsigned long lastUi = 0, lastSense = 0;

// live sensor values
float axv = 0, ayv = 0, azv = 0, gxv = 0, gyv = 0, gzv = 0;
int   soundLvl = 0;        // 0..100
bool  motion = false;
float lastMag = 1.0;
String ipStr = "";

#define C_BG 0x0000
#define C_TITLE 0xFD20
#define C_TEXT 0xFFFF
#define C_DIM 0x8410
#define C_SEL 0x07FF
#define C_GOOD 0x07E0
#define C_BAD 0xF800

// ---------- audio helpers ----------
void micOn()  { if (!M5.Mic.isEnabled())  { M5.Speaker.end(); M5.Mic.begin(); } }

int sampleSound() {           // records 0.1s, returns level 0..100
  micOn();
  if (!M5.Mic.record(meterBuf, METER_SAMPLES, SAMPLE_RATE)) return soundLvl;
  while (M5.Mic.isRecording()) delay(1);
  long sum = 0;
  for (int i = 0; i < METER_SAMPLES; i++) { int v = meterBuf[i]; if (v < 0) v = -v; sum += v; }
  int avg = sum / METER_SAMPLES;          // 0..~16000
  int lvl = avg / 60; if (lvl > 100) lvl = 100;
  return lvl;
}

void doBeep(int f) {
  M5.Mic.end();
  M5.Speaker.begin();
  M5.Speaker.tone(f, 300);
  delay(350);
  M5.Speaker.end();
  micOn();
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
 .dot{display:inline-block;width:12px;height:12px;border-radius:50%;background:#333}
 .on{background:#ff4040}
 audio{width:100%;margin-top:8px}
</style></head><body>
<h1>3DCRAFT Pocket</h1>
<div class="sub">لوحة التحكم — جهازك الذكي بالجيب</div>

<div class="card">
  <b>الاستماع المباشر</b>
  <div class="sub">صوت المكان يوصلك للموبايل عبر الواي فاي</div>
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
  <div class="row"><span class="lbl">Accel X/Y/Z</span><span id="ac">-</span></div>
  <div class="row"><span class="lbl">Gyro X/Y/Z</span><span id="gy">-</span></div>
</div>

<div class="card">
  <div class="row"><span class="lbl">البطارية</span><span id="bat">-</span></div>
  <button class="alt" onclick="beep()">🔊 تشغيل صفير</button>
</div>

<script>
let listening=false, au=document.getElementById('au');
function toggleListen(){
  listening=!listening;
  document.getElementById('btnL').textContent = listening?'⏹ إيقاف الاستماع':'▶ ابدأ الاستماع';
  if(listening) nextClip();
}
function nextClip(){ if(listening){ au.src='/listen.wav?x='+Date.now(); au.play().catch(()=>{}); } }
au.onended=nextClip;
au.onerror=()=>{ if(listening) setTimeout(nextClip,600); };
function beep(){ fetch('/beep'); }
async function tick(){
  try{
    let r=await fetch('/status'); let j=await r.json();
    document.getElementById('sv').textContent=j.snd+'%';
    document.getElementById('sf').style.width=j.snd+'%';
    document.getElementById('md').className='dot'+(j.mot?' on':'');
    document.getElementById('ac').textContent=j.ax+' / '+j.ay+' / '+j.az;
    document.getElementById('gy').textContent=j.gx+' / '+j.gy+' / '+j.gz;
    document.getElementById('bat').textContent=j.bat+'%';
  }catch(e){}
}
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

void handleListen() {
  if (!recBuf) { server.send(500, "text/plain", "no buffer"); return; }
  micOn();
  if (!M5.Mic.record(recBuf, LISTEN_SAMPLES, SAMPLE_RATE)) { server.send(500, "text/plain", "mic err"); return; }
  while (M5.Mic.isRecording()) delay(1);

  uint32_t dataBytes = LISTEN_SAMPLES * 2;
  uint32_t fileLen = 44 + dataBytes;
  uint8_t h[44];
  memcpy(h, "RIFF", 4);
  uint32_t chunk = fileLen - 8;
  h[4]=chunk; h[5]=chunk>>8; h[6]=chunk>>16; h[7]=chunk>>24;
  memcpy(h+8, "WAVEfmt ", 8);
  h[16]=16; h[17]=0; h[18]=0; h[19]=0;        // fmt size
  h[20]=1;  h[21]=0;                           // PCM
  h[22]=1;  h[23]=0;                           // mono
  uint32_t sr = SAMPLE_RATE;
  h[24]=sr; h[25]=sr>>8; h[26]=sr>>16; h[27]=sr>>24;
  uint32_t br = SAMPLE_RATE * 2;
  h[28]=br; h[29]=br>>8; h[30]=br>>16; h[31]=br>>24;
  h[32]=2; h[33]=0;                            // block align
  h[34]=16; h[35]=0;                           // bits
  memcpy(h+36, "data", 4);
  h[40]=dataBytes; h[41]=dataBytes>>8; h[42]=dataBytes>>16; h[43]=dataBytes>>24;

  WiFiClient client = server.client();
  client.print("HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nContent-Length: ");
  client.print(fileLen);
  client.print("\r\nConnection: close\r\n\r\n");
  client.write(h, 44);
  client.write((uint8_t*)recBuf, dataBytes);
}

// ---------- device screen ----------
void drawScreen() {
  M5.Display.fillScreen(C_BG);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(C_TITLE);
  M5.Display.setCursor(6, 8); M5.Display.print("Pocket");
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(C_SEL); M5.Display.setCursor(6, 30); M5.Display.print("v3.0  ready");

  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.setCursor(6, 52); M5.Display.print(USE_AP ? "AP (hotspot)" : "Wi-Fi join");
  M5.Display.setTextColor(C_TEXT, C_BG);
  M5.Display.setCursor(6, 66); M5.Display.print(USE_AP ? AP_SSID : STA_SSID);
  if (USE_AP) { M5.Display.setCursor(6, 80); M5.Display.print("pass:" AP_PASS); }
  M5.Display.setCursor(6, 96); M5.Display.print(ipStr);

  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.setCursor(6, 118); M5.Display.print("open in phone browser");
}

void drawLive() {
  // sound bar + motion dot + battery, bottom area
  M5.Display.fillRect(0, 138, W, 60, C_BG);
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(C_DIM, C_BG); M5.Display.setCursor(6, 140); M5.Display.print("SND");
  int bw = (W - 40) * soundLvl / 100;
  M5.Display.drawRect(34, 140, W - 40, 8, C_DIM);
  M5.Display.fillRect(34, 140, bw, 8, C_GOOD);
  M5.Display.setTextColor(C_DIM, C_BG); M5.Display.setCursor(6, 156); M5.Display.print("MOT");
  M5.Display.fillCircle(44, 160, 5, motion ? C_BAD : 0x2104);
  M5.Display.setTextColor(C_TEXT, C_BG);
  M5.Display.setCursor(6, 176); M5.Display.printf("Batt %d%%", M5.Power.getBatteryLevel());
  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.setCursor(6, H - 12); M5.Display.print("A:screen B:restart");
}

// ---------- setup / loop ----------
void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(0);
  M5.Display.setBrightness(120);
  W = M5.Display.width();
  H = M5.Display.height();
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
  server.begin();

  micOn();
  drawScreen();
  drawLive();
}

void loop() {
  M5.update();
  server.handleClient();

  // buttons
  if (M5.BtnA.wasClicked()) {
    screenOn = !screenOn;
    M5.Display.setBrightness(screenOn ? 120 : 0);
  }
  if (M5.BtnB.pressedFor(800)) { ESP.restart(); }

  // sensors every ~400ms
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

  // screen refresh every ~500ms
  if (screenOn && millis() - lastUi > 500) {
    lastUi = millis();
    drawLive();
  }
  delay(2);
}
