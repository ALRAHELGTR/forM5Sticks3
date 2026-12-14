/*
  3DCRAFT Pocket  v5.0  Smart Coach   |  M5StickS3 (ESP32-S3-N8R8)
  Library: M5Unified
  An on-device coach you FEED from the phone: add places / meals /
  exercises + your schedule. It keeps the clock, watches your motion,
  and suggests the right thing at the right time. Fully offline.
  A round robot character delivers the suggestions and roams the screen.
  Buttons:  A = pet / menu-select   B = open menu / menu-next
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

// ---- clock (set from phone) ----
int setH = 12, setM = 0;
unsigned long clockBase = 0;
int nowMin() {
  long m = (long)((millis() - clockBase) / 60000) + setH * 60 + setM;
  m %= 1440; if (m < 0) m += 1440; return (int)m;
}
String fmtHM(int m) { char b[6]; sprintf(b, "%02d:%02d", (m / 60) % 24, m % 60); return String(b); }
int parseHM(String s) { int c = s.indexOf(':'); if (c < 0) return -1; return s.substring(0, c).toInt() * 60 + s.substring(c + 1).toInt(); }

// ---- schedule ----
int wakeMin = 420, sleepMin = 1380;       // 07:00 , 23:00
int mealMin[3] = { 480, 780, 1200 };       // 08:00 , 13:00 , 20:00
int sitLimit = 60;                         // minutes still -> move
int hydrateEvery = 90;                     // minutes
bool coachOn = true;

// ---- fed items ----
#define NCAT 3
#define MAXITEM 8
String items[NCAT][MAXITEM];
int    itemCount[NCAT] = { 0, 0, 0 };
int    pickIdx[NCAT]   = { 0, 0, 0 };
const char* catKey[NCAT] = { "place", "meal", "exe" };

// ---- suggestions log ----
String sugLog[6];

// ---- live sensors ----
float axv = 0, ayv = 0, azv = 1, gxv = 0, gyv = 0, gzv = 0;
int   soundLvl = 0;
float lastMag = 1.0;
unsigned long lastActiveMs = 0, lastHydrateMs = 0;
int lastSchedMin = -1;
bool sleeping = false;

// ---- expression / message ----
enum Expr { E_IDLE, E_HAPPY, E_ALERT, E_SLEEP };
int expr = E_IDLE;
unsigned long exprUntil = 0, nextBlink = 0, blinkEnd = 0;
String screenMsg = "";
unsigned long msgUntil = 0;

// ---- robot motion ----
float rx = 67, ry = 70, vx = 1.5, vy = 1.2, bodyAngle = 0;
bool flipping = false;
unsigned long nextFlip = 0;
#define RROB 26
#define PLAY_TOP 24
#define PLAY_BOT 140

// ---- menu ----
bool menuOpen = false;
int  menuSel = 0;
const char* menuItems[] = { "Theme", "Brightness", "Coach On/Off", "Restart", "Close" };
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
void saveItems(int c) {
  String j = "";
  for (int i = 0; i < itemCount[c]; i++) { j += items[c][i]; if (i < itemCount[c] - 1) j += "\n"; }
  prefs.putString(catKey[c], j);
}
void loadItems(int c) {
  String j = prefs.getString(catKey[c], "");
  itemCount[c] = 0;
  while (j.length() && itemCount[c] < MAXITEM) {
    int n = j.indexOf('\n');
    String one = (n < 0) ? j : j.substring(0, n);
    if (one.length()) items[c][itemCount[c]++] = one;
    if (n < 0) break; j = j.substring(n + 1);
  }
}
void saveCoach() {
  prefs.putInt("wake", wakeMin); prefs.putInt("sleep", sleepMin);
  prefs.putInt("me0", mealMin[0]); prefs.putInt("me1", mealMin[1]); prefs.putInt("me2", mealMin[2]);
  prefs.putInt("sit", sitLimit); prefs.putInt("hyd", hydrateEvery);
  prefs.putBool("con", coachOn);
  prefs.putInt("theme", themeIdx); prefs.putString("name", devName);
}
void loadAll() {
  wakeMin = prefs.getInt("wake", 420); sleepMin = prefs.getInt("sleep", 1380);
  mealMin[0] = prefs.getInt("me0", 480); mealMin[1] = prefs.getInt("me1", 780); mealMin[2] = prefs.getInt("me2", 1200);
  sitLimit = prefs.getInt("sit", 60); hydrateEvery = prefs.getInt("hyd", 90);
  coachOn = prefs.getBool("con", true);
  themeIdx = prefs.getInt("theme", 0); devName = prefs.getString("name", "POCKET");
  for (int c = 0; c < NCAT; c++) loadItems(c);
}

String pick(int c) {
  if (itemCount[c] == 0) return "";
  String v = items[c][pickIdx[c] % itemCount[c]];
  pickIdx[c]++;
  return v;
}

// ---------- suggestions ----------
void addSug(String s) {
  String line = fmtHM(nowMin()) + "  " + s;
  for (int i = 5; i > 0; i--) sugLog[i] = sugLog[i - 1];
  sugLog[0] = line;
  screenMsg = s; msgUntil = millis() + 3500;
  expr = E_ALERT; exprUntil = millis() + 1600;
  beepN(1);
}

void coachTick() {
  if (!coachOn) return;
  int m = nowMin();
  unsigned long inactiveMin = (millis() - lastActiveMs) / 60000;
  bool awake = (wakeMin < sleepMin) ? (m >= wakeMin && m < sleepMin) : !(m >= sleepMin && m < wakeMin);
  sleeping = (!awake && inactiveMin > 20);

  // once-per-minute scheduled events
  if (m != lastSchedMin) {
    lastSchedMin = m;
    if (m == wakeMin) { String e = pick(2); addSug(e.length() ? "صباح الخير - جرب: " + e : "صباح الخير"); }
    if (m == sleepMin) addSug("وقت النوم - استعد للراحة");
    for (int i = 0; i < 3; i++) if (m == mealMin[i]) { String f = pick(1); addSug(f.length() ? "وقت الاكل: " + f : "وقت الاكل"); }
  }
  if (!awake) return;
  // inactivity -> move / exercise
  if (sitLimit > 0 && inactiveMin >= (unsigned)sitLimit) {
    String e = pick(2); addSug(e.length() ? "قوم تمرن: " + e : "قوم تمشى شوية");
    lastActiveMs = millis();
  }
  // hydrate
  if (hydrateEvery > 0 && (millis() - lastHydrateMs) / 60000 >= (unsigned)hydrateEvery) {
    addSug("اشرب ماي"); lastHydrateMs = millis();
  }
}

// periodic "revisit a place" every ~2h awake
unsigned long lastPlaceMs = 0;
void placeTick() {
  if (!coachOn) return;
  int m = nowMin();
  bool awake = (wakeMin < sleepMin) ? (m >= wakeMin && m < sleepMin) : !(m >= sleepMin && m < wakeMin);
  if (awake && itemCount[0] > 0 && (millis() - lastPlaceMs) > 7200000UL) {
    lastPlaceMs = millis();
    addSug("شرايك تزور: " + pick(0));
  }
}

// ---------- drawing ----------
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
  canvas.fillCircle(cx, cy, RROB, C_PANEL);
  canvas.drawCircle(cx, cy, RROB, ac);
  canvas.drawCircle(cx, cy, RROB - 1, ac);
  int a1x, a1y, a2x, a2y;
  rot(rx, ry, 0, -RROB, bodyAngle, a1x, a1y);
  rot(rx, ry, 0, -RROB - 9, bodyAngle, a2x, a2y);
  canvas.drawLine(a1x, a1y, a2x, a2y, C_DIM);
  canvas.fillCircle(a2x, a2y, 4 + soundLvl / 25, ac);
  for (int s = -1; s <= 1; s += 2) {
    int ex, ey; rot(rx, ry, s * 11, -4, bodyAngle, ex, ey);
    if (expr == E_SLEEP || sleeping || blink) {
      int l1x, l1y, l2x, l2y;
      rot(rx, ry, s * 11 - 6, -4, bodyAngle, l1x, l1y);
      rot(rx, ry, s * 11 + 6, -4, bodyAngle, l2x, l2y);
      canvas.drawLine(l1x, l1y, l2x, l2y, ac);
    } else if (expr == E_ALERT) {
      canvas.drawCircle(ex, ey, 7, 0xFFFF); canvas.fillCircle(ex, ey, 3, 0xFFFF);
    } else {
      canvas.fillCircle(ex, ey, 6, 0xFFFF);
      int px = flipping ? 0 : constrain((int)(ayv * 4), -3, 3);
      int py = flipping ? 0 : constrain((int)(axv * 4), -3, 3);
      canvas.fillCircle(ex + px, ey + py, 3, 0x0000);
    }
  }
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
  if (sleeping) { canvas.setTextColor(ac); canvas.setTextSize(1); canvas.setCursor(cx + RROB, cy - RROB); canvas.print("z"); }
}
void moveTick() {
  unsigned long now = millis();
  if (nextFlip == 0) nextFlip = now + 7000;
  if (sleeping) { bodyAngle = 0; return; }        // sleep in place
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
void drawTopBar(uint16_t ac) {
  canvas.fillRect(0, 0, W, 16, 0x0841);
  canvas.setTextSize(1);
  canvas.setTextColor(ac); canvas.setCursor(3, 4); canvas.print(fmtHM(nowMin()));
  canvas.setTextColor(C_TEXT); canvas.setCursor(W - 30, 4); canvas.printf("%d%%", M5.Power.getBatteryLevel());
}
void drawMenu(uint16_t ac) {
  canvas.fillScreen(C_BG); drawTopBar(ac);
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
  canvas.fillScreen(C_BG); drawTopBar(ac);
  canvas.drawRect(0, PLAY_TOP, W, PLAY_BOT - PLAY_TOP, 0x18E3);
  drawRobot(ac);
  if (millis() < msgUntil) {
    canvas.setTextColor(ac); canvas.setTextSize(1);
    // wrap message to 2 lines
    String s = screenMsg; if (s.length() > 20) { canvas.setCursor(6, PLAY_BOT + 6); canvas.print(s.substring(0, 20)); canvas.setCursor(6, PLAY_BOT + 18); canvas.print(s.substring(20, 40)); }
    else { int mw = s.length() * 6; canvas.setCursor((W - mw) / 2, PLAY_BOT + 10); canvas.print(s); }
  } else {
    canvas.setTextColor(ac); canvas.setTextSize(2);
    int nw = devName.length() * 12; canvas.setCursor((W - nw) / 2, PLAY_BOT + 6); canvas.print(devName);
  }
  canvas.setTextColor(C_DIM); canvas.setTextSize(1);
  canvas.setCursor(6, 176); canvas.print(coachOn ? "Coach ON" : "Coach OFF");
  canvas.setCursor(6, 190); canvas.print("SND");
  canvas.drawRect(34, 190, W - 44, 7, C_DIM);
  canvas.fillRect(34, 190, (W - 44) * soundLvl / 100, 7, ac);
  canvas.setTextColor(C_DIM);
  canvas.setCursor(6, H - 24); canvas.print(ipStr);
  canvas.setCursor(6, H - 12); canvas.print("B:menu  A:pet");
  canvas.pushSprite(0, 0);
}
void renderFrame() { uint16_t ac = themes[themeIdx]; if (menuOpen) drawMenu(ac); else drawScene(ac); }

// ---------- web ----------
const char PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="ar" dir="rtl"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Pocket Coach</title>
<style>
 body{background:#0b0f14;color:#e8edf2;font-family:system-ui,Arial;margin:0;padding:16px}
 h1{color:#ffb020;font-size:20px;margin:0 0 4px}
 .sub{color:#8aa;font-size:12px;margin-bottom:12px}
 .card{background:#121a22;border:1px solid #1e2a35;border-radius:12px;padding:14px;margin-bottom:12px}
 .row{display:flex;gap:8px;align-items:center;margin:6px 0}
 .row b{flex:1;font-size:13px;color:#cde}
 input,select{padding:9px;border-radius:8px;border:1px solid #2a3a46;background:#0e151c;color:#fff}
 input[type=time],input[type=number]{width:120px}
 button{background:#1b6ef3;color:#fff;border:0;border-radius:10px;padding:11px;font-size:15px;width:100%;margin-top:8px}
 button.g{background:#7a3df0}
 .li{display:flex;justify-content:space-between;background:#0e151c;border:1px solid #223;border-radius:8px;padding:8px;margin:4px 0;font-size:13px}
 .x{color:#f66;cursor:pointer}
 .log div{font-size:12px;color:#9cf;padding:3px 0;border-bottom:1px solid #1a2630}
</style></head><body>
<h1>🤖 Pocket Coach</h1>
<div class="sub">غذّي مدربك: ضيف أماكن ووجبات وتمارين وجدولك</div>

<div class="card">
  <b>أضف أشياء</b>
  <div class="row"><select id="cat"><option value="place">مكان زرته</option><option value="meal">وجبة</option><option value="exe">تمرين</option></select>
  <input id="iv" placeholder="اكتب..." style="flex:1"></div>
  <button class="g" onclick="addI()">➕ أضف</button>
  <div id="lists"></div>
</div>

<div class="card">
  <b>الجدول</b>
  <div class="row"><b>الوقت الحالي</b><input type="time" id="tnow"><button style="width:auto;margin:0;padding:9px 12px" onclick="setTime()">اضبط</button></div>
  <div class="row"><b>الاستيقاظ</b><input type="time" id="wk"></div>
  <div class="row"><b>النوم</b><input type="time" id="sl"></div>
  <div class="row"><b>وجبة 1</b><input type="time" id="cm0"></div>
  <div class="row"><b>وجبة 2</b><input type="time" id="cm1"></div>
  <div class="row"><b>وجبة 3</b><input type="time" id="cm2"></div>
  <div class="row"><b>تذكير حركة كل (دقيقة)</b><input type="number" id="sit"></div>
  <div class="row"><b>تذكير ماء كل (دقيقة)</b><input type="number" id="hyd"></div>
  <div class="row"><b>المدرب</b><input type="checkbox" id="con" style="width:auto"></div>
  <button onclick="saveC()">💾 حفظ الجدول</button>
</div>

<div class="card">
  <b>اقتراحات اليوم</b>
  <div class="log" id="log"></div>
  <button class="g" onclick="fetch('/beep')">🔊 صفير</button>
</div>

<script>
const CATN={place:'مكان',meal:'وجبة',exe:'تمرين'};
let st={};
async function load(){st=await(await fetch('/status')).json();build();}
function build(){
 let L='';['place','meal','exe'].forEach(c=>{(st.items[c]||[]).forEach((v,i)=>{
   L+=`<div class="li"><span>${CATN[c]}: ${v}</span><span class="x" onclick="del('${c}',${i})">✕</span></div>`;});});
 document.getElementById('lists').innerHTML=L;
 document.getElementById('tnow').value=st.time;
 document.getElementById('wk').value=st.wk;document.getElementById('sl').value=st.sl;
 document.getElementById('cm0').value=st.m0;document.getElementById('cm1').value=st.m1;document.getElementById('cm2').value=st.m2;
 document.getElementById('sit').value=st.sit;document.getElementById('hyd').value=st.hyd;
 document.getElementById('con').checked=st.con;
 document.getElementById('log').innerHTML=(st.sug||[]).filter(x=>x).map(x=>`<div>${x}</div>`).join('');
}
function addI(){let c=document.getElementById('cat').value,v=document.getElementById('iv').value.trim();
 if(!v)return;fetch('/additem?cat='+c+'&v='+encodeURIComponent(v)).then(()=>{document.getElementById('iv').value='';load();});}
function del(c,i){fetch('/delitem?cat='+c+'&i='+i).then(load);}
function setTime(){fetch('/settime?t='+document.getElementById('tnow').value).then(load);}
function saveC(){let q='wk='+document.getElementById('wk').value+'&sl='+document.getElementById('sl').value
 +'&cm0='+document.getElementById('cm0').value+'&cm1='+document.getElementById('cm1').value+'&cm2='+document.getElementById('cm2').value
 +'&sit='+document.getElementById('sit').value+'&hyd='+document.getElementById('hyd').value+'&con='+(document.getElementById('con').checked?1:0);
 fetch('/setcoach?'+q).then(()=>alert('انحفظ ✔'));}
setInterval(()=>{if(document.hidden)return;fetch('/status').then(r=>r.json()).then(j=>{st=j;document.getElementById('log').innerHTML=(j.sug||[]).filter(x=>x).map(x=>`<div>${x}</div>`).join('');});},5000);
load();
</script>
</body></html>
)HTML";

String jesc(String s) { s.replace("\\", ""); s.replace("\"", "'"); return s; }
void handleRoot() { server.send_P(200, "text/html", PAGE); }
void handleStatus() {
  String j = "{";
  j += "\"time\":\"" + fmtHM(nowMin()) + "\",";
  j += "\"wk\":\"" + fmtHM(wakeMin) + "\",\"sl\":\"" + fmtHM(sleepMin) + "\",";
  j += "\"m0\":\"" + fmtHM(mealMin[0]) + "\",\"m1\":\"" + fmtHM(mealMin[1]) + "\",\"m2\":\"" + fmtHM(mealMin[2]) + "\",";
  j += "\"sit\":" + String(sitLimit) + ",\"hyd\":" + String(hydrateEvery) + ",\"con\":" + String(coachOn ? "true" : "false") + ",";
  j += "\"items\":{";
  for (int c = 0; c < NCAT; c++) {
    j += "\"" + String(catKey[c]) + "\":[";
    for (int i = 0; i < itemCount[c]; i++) { j += "\"" + jesc(items[c][i]) + "\""; if (i < itemCount[c] - 1) j += ","; }
    j += "]"; if (c < NCAT - 1) j += ",";
  }
  j += "},\"sug\":[";
  for (int i = 0; i < 6; i++) { j += "\"" + jesc(sugLog[i]) + "\""; if (i < 5) j += ","; }
  j += "]}";
  server.send(200, "application/json", j);
}
int catIdx(String c) { for (int i = 0; i < NCAT; i++) if (c == catKey[i]) return i; return -1; }
void handleAdd() {
  int c = catIdx(server.arg("cat"));
  String v = server.arg("v"); v.trim();
  if (c >= 0 && v.length() && itemCount[c] < MAXITEM) { items[c][itemCount[c]++] = v.substring(0, 24); saveItems(c); }
  server.send(200, "text/plain", "ok");
}
void handleDel() {
  int c = catIdx(server.arg("cat")); int idx = server.arg("i").toInt();
  if (c >= 0 && idx >= 0 && idx < itemCount[c]) {
    for (int i = idx; i < itemCount[c] - 1; i++) items[c][i] = items[c][i + 1];
    itemCount[c]--; saveItems(c);
  }
  server.send(200, "text/plain", "ok");
}
void handleSetTime() {
  int m = parseHM(server.arg("t"));
  if (m >= 0) { setH = m / 60; setM = m % 60; clockBase = millis(); lastSchedMin = -1; }
  server.send(200, "text/plain", "ok");
}
void handleSetCoach() {
  int v;
  if ((v = parseHM(server.arg("wk"))) >= 0) wakeMin = v;
  if ((v = parseHM(server.arg("sl"))) >= 0) sleepMin = v;
  if ((v = parseHM(server.arg("cm0"))) >= 0) mealMin[0] = v;
  if ((v = parseHM(server.arg("cm1"))) >= 0) mealMin[1] = v;
  if ((v = parseHM(server.arg("cm2"))) >= 0) mealMin[2] = v;
  if (server.hasArg("sit")) sitLimit = constrain(server.arg("sit").toInt(), 0, 600);
  if (server.hasArg("hyd")) hydrateEvery = constrain(server.arg("hyd").toInt(), 0, 600);
  if (server.hasArg("con")) coachOn = (server.arg("con").toInt() == 1);
  saveCoach();
  server.send(200, "text/plain", "ok");
}
void handleBeep() { beepN(2); server.send(200, "text/plain", "ok"); }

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
  clockBase = millis(); lastActiveMs = millis(); lastHydrateMs = millis(); lastPlaceMs = millis();

  if (USE_AP) { WiFi.mode(WIFI_AP); WiFi.softAP(AP_SSID, AP_PASS); ipStr = WiFi.softAPIP().toString(); }
  else {
    WiFi.mode(WIFI_STA); WiFi.begin(STA_SSID, STA_PASS);
    unsigned long dl = millis() + 12000;
    while (WiFi.status() != WL_CONNECTED && millis() < dl) delay(200);
    ipStr = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : "no wifi";
  }
  server.on("/", handleRoot);
  server.on("/status", handleStatus);
  server.on("/additem", handleAdd);
  server.on("/delitem", handleDel);
  server.on("/settime", handleSetTime);
  server.on("/setcoach", handleSetCoach);
  server.on("/beep", handleBeep);
  server.begin();
  micOn();
}

unsigned long lastSense = 0, lastFrame = 0, lastImu = 0, lastCoach = 0;

void menuActivate() {
  switch (menuSel) {
    case 0: themeIdx = (themeIdx + 1) % THEME_N; saveCoach(); break;
    case 1: brightVal = (brightVal == 60) ? 120 : (brightVal == 120) ? 200 : 60; M5.Display.setBrightness(brightVal); break;
    case 2: coachOn = !coachOn; saveCoach(); menuOpen = false; break;
    case 3: ESP.restart(); break;
    case 4: menuOpen = false; break;
  }
}

void loop() {
  M5.update();
  server.handleClient();

  if (!screenOn) {
    if (M5.BtnA.wasClicked() || M5.BtnB.wasClicked()) { screenOn = true; M5.Display.setBrightness(brightVal); }
  } else if (menuOpen) {
    if (M5.BtnB.wasClicked()) menuSel = (menuSel + 1) % MENU_N;
    if (M5.BtnA.wasClicked()) menuActivate();
  } else {
    if (M5.BtnB.wasClicked()) { menuOpen = true; menuSel = 0; }
    if (M5.BtnA.wasClicked()) { expr = E_HAPPY; exprUntil = millis() + 1500; }
  }

  if (millis() - lastImu > 60) {
    lastImu = millis();
    M5.Imu.update();
    auto d = M5.Imu.getImuData();
    axv = d.accel.x; ayv = d.accel.y; azv = d.accel.z;
    gxv = d.gyro.x;  gyv = d.gyro.y;  gzv = d.gyro.z;
    float mag = sqrt(axv * axv + ayv * ayv + azv * azv);
    if (fabs(mag - lastMag) > 0.2) lastActiveMs = millis();
    lastMag = mag;
  }

  if (millis() - lastSense > 400) { lastSense = millis(); soundLvl = sampleSound(); }

  if (millis() - lastCoach > 2000) { lastCoach = millis(); coachTick(); placeTick(); }

  if (screenOn && millis() - lastFrame > 55) { lastFrame = millis(); renderFrame(); }
  delay(2);
}
