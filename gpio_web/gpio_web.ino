/*
  gpio_web.ino : set each display pad HIGH (3.3 V), LOW (0 V) or FLOAT from a
  web page, to test the LCM-244002-A1 by hand.

  The ESP32-S3 makes its own Wi-Fi:  SSID  LCD-Tester   password  lcdtest123
  Then open  http://192.168.4.1  on your phone or PC.

  A GPIO can only be 0 V or 3.3 V. "PWM" gives an average in between
  (useful to dim the backlight once it is found).
*/
#include <WiFi.h>
#include <WebServer.h>

struct Line { int gpio; const char *pads; };
const Line L[] = {
  {11, "1, 2"}, {9, "3"}, {8, "4"}, {18, "5"}, {17, "6"}, {15, "7"},
  {7, "8"}, {6, "9"}, {5, "10"}, {4, "11"}, {10, "12, 13, 14"},
};
const int N = sizeof(L) / sizeof(L[0]);
char mode[N];          // 'h' high, 'l' low, 'f' float, 'p' pwm
int duty[N];           // 0..255 for pwm

WebServer server(80);

int idxOf(int gpio) { for (int i = 0; i < N; i++) if (L[i].gpio == gpio) return i; return -1; }

void apply(int i) {
  static bool attached[N] = {false};
  int g = L[i].gpio;
  if (attached[i]) { ledcDetach(g); attached[i] = false; }
  if (mode[i] == 'p') attached[i] = true;
  switch (mode[i]) {
    case 'h': pinMode(g, OUTPUT); digitalWrite(g, HIGH); break;
    case 'l': pinMode(g, OUTPUT); digitalWrite(g, LOW);  break;
    case 'p': ledcAttach(g, 5000, 8); ledcWrite(g, duty[i]); break;
    default:  pinMode(g, INPUT); break;
  }
}

const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>LCD pad tester</title>
<style>
body{font-family:system-ui,sans-serif;margin:16px;background:#f6f6f4;color:#222}
h1{font-size:20px;font-weight:500;margin:0 0 4px}p{margin:0 0 12px;color:#666;font-size:14px}
table{border-collapse:collapse;width:100%;max-width:640px;background:#fff;border-radius:10px;overflow:hidden}
td,th{padding:8px;border-bottom:1px solid #eee;font-size:15px;text-align:left}
th{font-weight:500;color:#666;font-size:13px}
button{border:1px solid #ccc;background:#fff;border-radius:6px;padding:7px 10px;font-size:14px;margin:1px;cursor:pointer}
button.on{color:#fff;border-color:transparent}
button.h.on{background:#c0392b}button.l.on{background:#2c3e50}button.f.on{background:#888}button.p.on{background:#8e44ad}
input[type=range]{width:90px;vertical-align:middle}
.lvl{font-size:12px;color:#888}
#all{margin:12px 0}
</style></head><body>
<h1>LCD pad tester</h1>
<p>HIGH = 3.3 V, LOW = 0 V, Float = disconnected, PWM = 0&ndash;3.3 V average.</p>
<div id="all"><button onclick="allf()">All float</button></div>
<table id="t"><tr><th>Pad</th><th>GPIO</th><th>Set</th><th>Reads</th></tr></table>
<script>
let st=[];
function row(x){return `<tr><td><b>${x.pads}</b></td><td>${x.g}</td><td>
<button class="h ${x.m=='h'?'on':''}" onclick="set(${x.g},'h')">HIGH</button>
<button class="l ${x.m=='l'?'on':''}" onclick="set(${x.g},'l')">LOW</button>
<button class="f ${x.m=='f'?'on':''}" onclick="set(${x.g},'f')">Float</button>
<button class="p ${x.m=='p'?'on':''}" onclick="set(${x.g},'p')">PWM</button>
<input type="range" min="0" max="255" value="${x.d}" onchange="pw(${x.g},this.value)">
</td><td class="lvl">${x.r}</td></tr>`}
function draw(){document.getElementById('t').innerHTML='<tr><th>Pad</th><th>GPIO</th><th>Set</th><th>Reads</th></tr>'+st.map(row).join('')}
async function load(){st=await (await fetch('/state')).json();draw()}
async function set(g,m){await fetch(`/set?g=${g}&m=${m}`);load()}
async function pw(g,d){await fetch(`/set?g=${g}&m=p&d=${d}`);load()}
async function allf(){await fetch('/allf');load()}
load();setInterval(load,2000);
</script></body></html>)HTML";

void handleState() {
  String j = "[";
  for (int i = 0; i < N; i++) {
    int r = digitalRead(L[i].gpio);
    j += "{\"pads\":\"" + String(L[i].pads) + "\",\"g\":" + L[i].gpio +
         ",\"m\":\"" + mode[i] + "\",\"d\":" + duty[i] +
         ",\"r\":\"" + (mode[i] == 'p' ? "pwm" : (r ? "1 (high)" : "0 (low)")) + "\"}";
    if (i < N - 1) j += ",";
  }
  server.send(200, "application/json", j + "]");
}

void handleSet() {
  int i = idxOf(server.arg("g").toInt());
  String m = server.arg("m");
  if (i < 0 || m.length() != 1 || String("hlfp").indexOf(m[0]) < 0) {
    server.send(400, "text/plain", "bad request"); return;
  }
  if (server.hasArg("d")) duty[i] = constrain(server.arg("d").toInt(), 0, 255);
  mode[i] = m[0];
  apply(i);
  Serial.printf("pad %s (GPIO%d) -> %c%s\n", L[i].pads, L[i].gpio, mode[i],
                mode[i] == 'p' ? (" duty " + String(duty[i])).c_str() : "");
  server.send(200, "text/plain", "ok");
}

void handleAllFloat() {
  for (int i = 0; i < N; i++) { mode[i] = 'f'; apply(i); }
  Serial.println("all float");
  server.send(200, "text/plain", "ok");
}

void setup() {
  Serial.begin(115200);
  for (int i = 0; i < N; i++) { mode[i] = 'f'; duty[i] = 128; pinMode(L[i].gpio, INPUT); }
  WiFi.mode(WIFI_AP);
  WiFi.softAP("LCD-Tester", "lcdtest123");
  server.on("/", [] { server.send_P(200, "text/html", PAGE); });
  server.on("/state", handleState);
  server.on("/set", handleSet);
  server.on("/allf", handleAllFloat);
  server.begin();
  Serial.printf("\nWi-Fi 'LCD-Tester' up. Open http://%s\n", WiFi.softAPIP().toString().c_str());
}

void loop() { server.handleClient(); }
