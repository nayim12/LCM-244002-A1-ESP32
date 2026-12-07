/*
  lcd_fast.ino : fast hardware-SPI demo for the LCM-244002-A1 2.4" 240x320 LCD.

  Pinout (pad -> signal -> ESP32-S3 GPIO in the current wiring):
     2 GND      GND                       9  IOVCC   3V3 rail (tied with 10, 11)
     3 CS       GPIO4                     10 VCI     3V3 rail
     5 SCK      GPIO5                     11 LED+    3V3 rail
     6 SDA      GPIO6                     12-14 LED- GPIO10 held LOW (or GND)
     7 RESET    GPIO7
  Pads 1 (NC), 4 (D/C, unused in 3-wire mode) and 8 (TE) are not needed.

  Serial (115200) prints timings. Change SPI_HZ to try other clock speeds.

  Web page: joins the WiFi set in wifi_secrets.h (copy wifi_secrets.example.h). Open the IP
  shown on the display / serial in a browser to set the SPI MHz.
*/
#include "LCD9.h"
#include <Fonts/FreeSansBold12pt7b.h>
#include <WiFi.h>
#include <WebServer.h>
#include "wifi_secrets.h"
#include <Preferences.h>

#include "anims.h"
#include "video.h"
#include "monitor.h"

WebServer server(80);
Preferences prefs;                            // remembers the monitor theme across restarts
uint32_t lastFillUs = 0, lastFps = 0;
bool wifiShown = false;

// 0 = test screen + bouncing box, 1 = plasma, 2 = tunnel, 3 = fire, 4 = cycle all,
// 5 = video stream, 6 = PSRAM clip, 7 = PC monitor
int mode = 4;
const uint32_t CYCLE_MS = 8000;
uint32_t animFrame = 0, cycleStart = 0;
int cycleWhich = 1;

uint32_t SPI_HZ = 60000000;   // asks 60 MHz; ESP32-S3 SPI = 80/n, so the real clock is 40 MHz
// Serial: send  m<MHz>  (e.g. m8, m10, m16) to change speed and redraw the demo.

const int PIN_CS = 4, PIN_SCK = 5, PIN_SDA = 6, PIN_RST = 7;
const int PWR_LEDK = 10;

LCD9 tft(PIN_SCK, PIN_SDA, PIN_CS, PIN_RST, SPI_HZ);

void powerPanel() {
  pinMode(PWR_LEDK, OUTPUT);     digitalWrite(PWR_LEDK, LOW);      // backlight on
  delay(50);
}

uint32_t timeFill(uint16_t c) {
  uint32_t t = micros();
  tft.fillScreen(c);
  return micros() - t;
}

void setup() {
  Serial.begin(115200);
  delay(300);
  powerPanel();
  if (!tft.begin()) { Serial.println("SPI init failed"); while (true) delay(1000); }

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);          // connects in the background
  server.on("/", handleRoot);
  server.on("/set", handleSet);
  server.on("/status", handleStatus);
  server.on("/anim", handleAnim);
  server.on("/theme", handleTheme);
  server.begin();
  anim::init();
  video::begin(tft);
  video::beginUpload();
  mon::begin();
  prefs.begin("lcd", false);
  mon::theme = constrain(prefs.getInt("theme", 1), 0, mon::THEMES - 1);

  demo();
}

// ---------------- web page ----------------
const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1"><title>LCD SPI speed</title>
<style>
body{font-family:system-ui,sans-serif;background:#111;color:#eee;margin:0;padding:16px;max-width:480px}
h1{font-size:20px;margin:0 0 4px}.sub{color:#999;font-size:13px;margin-bottom:16px}
.card{background:#1c1c1c;border-radius:10px;padding:14px;margin-bottom:12px}
.big{font-size:34px;font-weight:700}.row{display:flex;gap:8px;flex-wrap:wrap}
button{background:#2a6df4;color:#fff;border:0;border-radius:8px;padding:12px 14px;font-size:16px;flex:1 0 60px}
button.on{background:#2fb35a}input{font-size:18px;padding:10px;border-radius:8px;border:0;width:90px}
.k{color:#999;font-size:13px}#msg{color:#ffcc55;min-height:20px;margin-top:8px}
</style></head><body>
<h1>LCM-244002-A1 display</h1><div class="sub">ESP32-S3 &middot; 3-wire 9-bit SPI</div>
<div class="card"><div class="k">Current SPI clock</div><div class="big" id="mhz">-</div>
<div class="k">Full-screen fill: <b id="fill">-</b> ms &middot; box fps: <b id="fps">-</b></div></div>
<div class="card"><div class="k" style="margin-bottom:8px">Set speed in MHz (redraws the test screen)</div>
<div class="row" id="btns"></div>
<div class="row" style="margin-top:10px;align-items:center">
<input id="cust" type="number" min="1" max="80" step="0.1" placeholder="MHz"><button onclick="setMhz(cust.value)">Set</button></div>
<div id="msg"></div></div>
<div class="card"><div class="k" style="margin-bottom:8px">Full-screen animation &middot; <b id="afps">-</b> fps</div>
<div class="row" id="anims"></div></div>
<div class="card"><div class="k" style="margin-bottom:8px">PC monitor theme (saved on the ESP32)</div>
<div class="row" id="themes"></div><div class="k" id="tdesc" style="margin-top:8px"></div></div>
<div class="k">ESP32 SPI clock = 80 MHz / n, so the real speed is rounded to 80, 40, 26.7, 20, 16, 13.3, 10 ...</div>
<script>
const P=[5,10,16,20,26.7,40,80];
P.forEach(m=>{const b=document.createElement('button');b.textContent=m;b.onclick=()=>setMhz(m);b.dataset.m=m;btns.appendChild(b)});
const A={0:'Test screen',1:'Plasma',2:'Tunnel',3:'Fire',4:'Cycle all',7:'PC monitor'};
const T={3:['1 Classic','Plain cards: CPU/GPU load with graphs, RAM, VRAM, network, disk'],
4:['2 Neon','First futuristic HUD: segmented ring gauges, core grid, glowing graph, watts, IPs'],
0:['3 HUD','Hex-grid HUD: hexagon cores, power rings, scan sweep, glitch effects'],
1:['4 Reactor','Amber/teal reactor rings, radar sweep, core equalizer'],
2:['5 Quantum','3D rotating core sphere, orbit ring, synthwave grid floor']};
[3,4,0,1,2].forEach(i=>{const [n,d]=T[i];const b=document.createElement('button');b.textContent=n;b.dataset.t=i;b.title=d;
b.onclick=async()=>{show(await (await fetch('/theme?t='+i)).json())};themes.appendChild(b)});
Object.entries(A).forEach(([i,n])=>{const b=document.createElement('button');b.textContent=n;b.dataset.a=i;
b.onclick=async()=>{show(await (await fetch('/anim?m='+i)).json())};anims.appendChild(b)});
function show(j){mhz.textContent=(j.hz/1e6).toFixed(1)+' MHz';fill.textContent=(j.fill/1000).toFixed(1);fps.textContent=j.mode?'-':j.fps;
afps.textContent=j.mode?j.fps:'-';document.querySelectorAll('#anims button').forEach(b=>b.classList.toggle('on',b.dataset.a==j.mode));
document.querySelectorAll('#themes button').forEach(b=>b.classList.toggle('on',b.dataset.t==j.theme));
tdesc.textContent=T[j.theme]?T[j.theme][1]:'';
document.querySelectorAll('#btns button').forEach(b=>b.classList.toggle('on',Math.abs(b.dataset.m*1e6-j.hz)<5e5));}
async function setMhz(m){if(!m)return;msg.textContent='Setting '+m+' MHz and redrawing...';
try{const j=await (await fetch('/set?mhz='+m)).json();msg.textContent=j.ok?'Done - check the screen':'Rejected';show(j);}catch(e){msg.textContent='No reply';}}
async function poll(){try{show(await (await fetch('/status')).json())}catch(e){}}
poll();setInterval(poll,2000);
</script></body></html>)HTML";

String statusJson(bool ok) {
  return String("{\"ok\":") + (ok ? "true" : "false") + ",\"hz\":" + tft.spiHz() +
         ",\"fill\":" + lastFillUs + ",\"fps\":" + lastFps + ",\"mode\":" + mode + ",\"theme\":" + mon::theme + "}";
}
void setMode(int m) {
  if (mode == 5 && m != 5) video::stop();
  if (mode >= 5 && m < 5) tft.setRotation(0);
  mode = m; animFrame = 0; cycleStart = millis(); cycleWhich = 1; lastFps = 0;
  Serial.printf("mode: %s\n", anim::NAMES[m]);
  if (m == 0) demo();
  if (m == 7) { tft.setRotation(1); mon::render(tft); }
}
void handleAnim() {
  int m = server.arg("m").toInt();
  if (m >= 7 && m <= 9) { setTheme(m - 7); m = 7; }
  if ((m >= 0 && m <= 4) || m == 7) setMode(m);
  server.send(200, "application/json", statusJson(true));
}
void setTheme(int t) {
  t = constrain(t, 0, mon::THEMES - 1);
  mon::theme = t;
  prefs.putInt("theme", t);
  Serial.printf("monitor theme: %d\n", t);
}
void handleTheme() {                         // /theme?t=0|1|2 : pick the theme and show the monitor
  setTheme(server.arg("t").toInt());
  if (mode != 7 && mode != 5 && mode != 6) setMode(7);
  server.send(200, "application/json", statusJson(true));
}
void handleRoot()   { server.send_P(200, "text/html", PAGE); }
void handleStatus() { server.send(200, "application/json", statusJson(true)); }
void handleSet() {
  float mhz = server.arg("mhz").toFloat();
  bool ok = mhz >= 1 && mhz <= 80 && tft.setSpeed((uint32_t)(mhz * 1e6));
  if (ok) { Serial.printf("web: asked %.1f MHz, real %.2f MHz\n", mhz, tft.spiHz() / 1e6); if (mode == 0) demo(); }
  server.send(200, "application/json", statusJson(ok));
}

void showIp() {
  tft.fillRect(0, 92, 240, 14, 0x0000);
  tft.setFont(); tft.setTextSize(1); tft.setCursor(12, 95);
  if (WiFi.status() == WL_CONNECTED) {
    tft.setTextColor(0x07E0);
    tft.printf("http://%s", WiFi.localIP().toString().c_str());
  } else {
    tft.setTextColor(0xFBE0);
    tft.printf("WiFi \"%s\": connecting...", WIFI_SSID);
  }
}

void demo() {
  Serial.printf("\nlcd_fast: SPI %lu Hz\n", (unsigned long)tft.spiHz());

  const uint16_t cols[] = {0xF800, 0x07E0, 0x001F, 0xFFFF, 0x0000};
  const char *names[] = {"red", "green", "blue", "white", "black"};
  for (int i = 0; i < 5; i++) {
    uint32_t us = timeFill(cols[i]);
    Serial.printf("fillScreen %-5s : %lu us\n", names[i], (unsigned long)us);
    lastFillUs = us;
    delay(300);
  }

  // Text and shapes
  tft.fillScreen(0x0000);
  tft.setFont(&FreeSansBold12pt7b);
  tft.setTextColor(0xFFFF);
  tft.setCursor(12, 36);
  tft.print("LCM-244002-A1");
  tft.setFont();
  tft.setTextSize(2);
  tft.setTextColor(0x07FF);
  tft.setCursor(12, 56);
  tft.print("ESP32-S3  9-bit SPI");
  tft.setTextColor(0xFFE0);
  tft.setCursor(12, 80);
  tft.printf("%lu MHz", (unsigned long)(tft.spiHz() / 1000000));

  const uint16_t bars[] = {0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000};
  for (int i = 0; i < 8; i++) tft.fillRect(i * 30, 110, 30, 60, bars[i]);
  tft.drawRect(0, 110, 240, 60, 0x8410);

  tft.fillCircle(60, 230, 35, 0xF800);
  tft.drawCircle(60, 230, 40, 0xFFFF);
  tft.fillTriangle(120, 270, 160, 195, 200, 270, 0x07E0);
  tft.fillRoundRect(140, 280, 90, 30, 8, 0x001F);
  tft.setTextSize(1);
  tft.setTextColor(0xFFFF);
  tft.setCursor(156, 291);
  tft.print("it works!");
  showIp();
  Serial.println("demo drawn; starting bouncing box with FPS counter");
  delay(2500);
}

// Bouncing box + FPS counter in the bottom strip.
int bx = 20, by = 190, dx = 3, dy = 2;
uint32_t frames = 0, lastT = 0;

void loop() {
  server.handleClient();
  bool up = WiFi.status() == WL_CONNECTED;
  if (up != wifiShown) {
    wifiShown = up;
    showIp();
    if (up) Serial.printf("WiFi connected: open http://%s\n", WiFi.localIP().toString().c_str());
  }
  if (Serial.available()) {
    String c = Serial.readStringUntil('\n'); c.trim();
    if (c.startsWith("m")) {
      float mhz = c.substring(1).toFloat();
      if (mhz > 0.1 && mhz <= 80 && tft.setSpeed((uint32_t)(mhz * 1e6))) {
        Serial.printf("asked %.1f MHz, real %.2f MHz\n", mhz, tft.spiHz() / 1e6);
        if (mode == 0) demo();
      }
      else Serial.println("bad speed");
    } else if (c.startsWith("a")) {          // a0..a4: test screen, plasma, tunnel, fire, cycle; a7 monitor
      int m = c.substring(1).toInt();       // a7 HUD, a8 Reactor, a9 Quantum monitor
      if (m >= 7 && m <= 9) { setTheme(m - 7); m = 7; }
      if ((m >= 0 && m <= 4) || m == 7) setMode(m);
    }
  }

  // ---- PC monitor (pc_monitor/pc_monitor.py sends UDP packets) ----
  if (mon::poll() && mode < 5) { Serial.println("monitor: PC data arriving"); setMode(7); }
  if (mode == 7) {
    if (mon::due()) {                         // ~15 fps: values glide, rings spin
      uint32_t t0 = millis();
      mon::render(tft);
      static uint32_t n = 0, sum = 0;
      sum += millis() - t0;
      if (++n == 150) { Serial.printf("monitor: %lu ms per frame\n", (unsigned long)(sum / n)); n = sum = 0; }
    }
    // (falls through so a video upload / stream can still take over)
  }

  // ---- clip upload into PSRAM (video/upload_psram.py), then local playback ----
  if (video::pollUpload()) {
    if (mode == 5) video::stop();
    mode = 6; lastFps = 0; frames = 0; lastT = millis();
    video::usDecode = 0;
    tft.setRotation(1);
    tft.fillScreen(0x0000);
  }
  if (mode == 6) {
    video::playStep();
    uint32_t now = millis();
    if (now - lastT >= 1000) {
      uint32_t n = video::frames;
      Serial.printf("psram fps: %lu  (target %.1f)  decode+draw %lu ms per frame\n", (unsigned long)n,
                    video::clipFps100 / 100.0, n ? video::usDecode / n / 1000 : 0);
      lastFps = n; video::frames = 0; video::usDecode = 0; lastT = now;
    }
    if (!video::poll()) return;               // a live stream takes over if one connects
    mode = 5; lastFps = 0;
    tft.setRotation(1); tft.fillScreen(0x0000);
  }

  // ---- video stream from the PC (video/stream_video.py) ----
  if (video::poll()) {
    Serial.printf("video: sender connected from %s\n", video::client.remoteIP().toString().c_str());
    if (mode != 5) { mode = 5; lastFps = 0; }
    tft.setRotation(1);                      // landscape 320x240
    tft.fillScreen(0x0000);
  }
  if (mode == 5) {
    if (!video::active()) {
      Serial.println("video: sender gone, back to animations");
      tft.setRotation(0);
      mode = 0; setMode(4);
      return;
    }
    if (video::step()) frames++;
    uint32_t now = millis();
    if (now - lastT >= 1000) {
      Serial.printf("video fps: %lu  (%lu KB/s)  read %lu ms  decode+draw %lu ms per frame\n", (unsigned long)frames,
                    (unsigned long)(video::bytes / 1024), frames ? video::usRead / frames / 1000 : 0,
                    frames ? video::usDecode / frames / 1000 : 0);
      video::usRead = video::usDecode = 0;
      lastFps = frames; frames = 0; video::bytes = 0; lastT = now;
    }
    return;
  }

  if (mode == 7) return;

  if (mode != 0) {                           // full-screen animation
    int which = mode;
    if (mode == 4) {
      if (millis() - cycleStart > CYCLE_MS) { cycleStart = millis(); cycleWhich = cycleWhich % anim::COUNT + 1; }
      which = cycleWhich;
    }
    anim::draw(tft, which, animFrame++);
    frames++;
    uint32_t now = millis();
    if (now - lastT >= 1000) {
      Serial.printf("%s fps: %lu\n", anim::NAMES[which], (unsigned long)frames);
      lastFps = frames; frames = 0; lastT = now;
    }
    return;
  }

  const int top = 185, bottom = 320, size = 24;
  tft.fillRect(bx, by, size, size, 0x0000);       // erase
  bx += dx; by += dy;
  if (bx <= 0 || bx + size >= 240) dx = -dx;
  if (by <= top || by + size >= bottom) dy = -dy;
  tft.fillRect(bx, by, size, size, 0xFD20);       // orange box
  frames++;
  uint32_t now = millis();
  if (now - lastT >= 1000) {
    tft.fillRect(0, 175, 240, 10, 0x0000);
    tft.setTextSize(1); tft.setTextColor(0x07E0); tft.setCursor(4, 176);
    tft.printf("box fps: %lu", (unsigned long)frames);
    Serial.printf("box fps: %lu\n", (unsigned long)frames);
    lastFps = frames;
    frames = 0; lastT = now;
  }
}
