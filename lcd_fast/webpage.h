// webpage.h : the control page served at "/".
// Cards: SPI clock, monitor theme, WiFi (scan + connect), PC install command.
#pragma once

const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1"><title>LCD Monitor</title>
<style>
body{font-family:system-ui,sans-serif;background:#0b0d12;color:#e8eef5;margin:0;padding:16px;max-width:520px}
h1{font-size:20px;margin:0 0 2px}.sub{color:#8a96a8;font-size:13px;margin-bottom:14px}
.card{background:#151a23;border:1px solid #232b38;border-radius:12px;padding:14px;margin-bottom:12px}
.t{font-weight:600;margin-bottom:10px;display:flex;justify-content:space-between;align-items:center}
.k{color:#8a96a8;font-size:13px}.row{display:flex;gap:8px;flex-wrap:wrap;align-items:center}
button{background:#2a6df4;color:#fff;border:0;border-radius:8px;padding:11px 14px;font-size:15px;cursor:pointer}
button.on{background:#20a55a}button.g{background:#2b3442}
.th button{flex:1 0 80px}
input,select{font-size:16px;padding:10px;border-radius:8px;border:1px solid #2b3442;background:#0b0d12;color:#e8eef5;box-sizing:border-box}
.full{width:100%;margin-bottom:8px}
textarea{width:100%;box-sizing:border-box;height:118px;font:12px/1.4 Consolas,monospace;background:#0b0d12;color:#9fe3ff;
border:1px solid #2b3442;border-radius:8px;padding:8px;resize:vertical}
.msg{color:#ffcc55;min-height:18px;margin-top:8px;font-size:14px}.ok{color:#4fd58a}.big{font-size:26px;font-weight:700}
.pill{font-size:12px;padding:3px 8px;border-radius:20px;background:#2b3442}
</style></head><body>
<h1>LCD Monitor</h1><div class="sub">LCM-244002-A1 &middot; ESP32-S3</div>

<div class="card"><div class="t">SPI clock <span class="big" id="mhz">-</span></div>
<div class="row"><input id="cust" type="number" min="1" max="80" step="0.1" placeholder="MHz" style="width:110px">
<button onclick="setMhz(cust.value)">Set</button></div>
<div class="k" style="margin-top:8px">The real clock is 80 MHz / n (80, 40, 26.7, 20 ...). Asking for 60 gives 40.</div>
<div class="msg" id="mmsg"></div></div>

<div class="card"><div class="t">Monitor theme</div>
<div class="row th" id="themes"></div><div class="k" id="tdesc" style="margin-top:8px"></div></div>

<div class="card"><div class="t">WiFi <span class="pill" id="wst">-</span></div>
<div class="row" style="margin-bottom:8px"><select id="nets" class="full" style="flex:1;margin:0" onchange="if(this.value)ssid.value=this.value">
<option value="">Choose a network...</option></select><button class="g" onclick="scan()" id="sbtn">Scan</button></div>
<input id="ssid" class="full" placeholder="Network name (SSID)" autocomplete="off">
<input id="pass" class="full" type="password" placeholder="Password (empty for open network)">
<div class="row"><label class="k"><input type="checkbox" onchange="pass.type=this.checked?'text':'password'"> show password</label>
<button style="margin-left:auto" onclick="join()">Connect</button></div>
<div class="msg" id="wmsg"></div></div>

<div class="card"><div class="t">PC install</div>
<div class="k" style="margin-bottom:8px">Paste into <b>PowerShell</b> on the PC (needs Python 3). It downloads the sender from this display,
installs psutil, starts it now and adds it to Windows startup. The PC must be on the same WiFi / network.</div>
<textarea id="cmd" readonly></textarea>
<div class="row" style="margin-top:8px"><button onclick="copyCmd()">Copy command</button><span class="k" id="cmsg"></span></div>
<div class="k" style="margin-top:8px">To remove: delete "LCD Monitor" from shell:startup and the folder %LOCALAPPDATA%\LCDMonitor.</div></div>

<script>
const T={3:['1 Classic','Plain cards: CPU/GPU load with graphs, RAM, VRAM, network, disk'],
4:['2 Neon','Segmented ring gauges, core grid, glowing graph, watts, IPs'],
0:['3 HUD','Hex-grid HUD: hexagon cores, 3-colour rings, power rings'],
1:['4 Reactor','Amber/teal reactor rings, radar sweep, core equalizer'],
2:['5 Quantum','3D rotating core sphere, orbit ring, synthwave grid floor']};
[3,4,0,1,2].forEach(i=>{const b=document.createElement('button');b.textContent=T[i][0];b.dataset.t=i;
b.onclick=async()=>{show(await (await fetch('/theme?t='+i)).json())};themes.appendChild(b)});
let host='';
function installCmd(h){
return `$d="$env:LOCALAPPDATA\\LCDMonitor"; New-Item -ItemType Directory -Force $d | Out-Null; `+
`Invoke-WebRequest -UseBasicParsing http://${h}/pc_monitor.py -OutFile "$d\\pc_monitor.py"; `+
`python -m pip install --user --quiet psutil; `+
`$l=(New-Object -ComObject WScript.Shell).CreateShortcut("$([Environment]::GetFolderPath('Startup'))\\LCD Monitor.lnk"); `+
`$l.TargetPath=(Get-Command pythonw).Source; $l.Arguments="\`"$d\\pc_monitor.py\`""; $l.WorkingDirectory=$d; $l.Save(); `+
`Start-Process $l.TargetPath $l.Arguments; "LCD Monitor installed"`;}
function show(j){
mhz.textContent=(j.hz/1e6).toFixed(1)+' MHz';
document.querySelectorAll('#themes button').forEach(b=>b.classList.toggle('on',b.dataset.t==j.theme));
tdesc.textContent=T[j.theme]?T[j.theme][1]:'';
if(j.wifi){const w=j.wifi;
wst.textContent=w.up?('Connected: '+w.ssid+' · '+w.ip):(w.ap?'Setup hotspot: '+w.apname:'Connecting...');
wst.className='pill'+(w.up?' ok':'');
const h=w.up?w.ip:location.host;
if(h!==host){host=h;cmd.value=installCmd(h)+(w.up?'':'\r\n# Note: connect the display to your WiFi first, then reload this page.');}}}
async function setMhz(m){if(!m)return;mmsg.textContent='Setting '+m+' MHz...';
try{const j=await (await fetch('/set?mhz='+m)).json();mmsg.textContent=j.ok?'Real clock: '+(j.hz/1e6).toFixed(1)+' MHz':'Rejected';show(j);}catch(e){mmsg.textContent='No reply';}}
async function scan(){sbtn.textContent='...';try{const l=await (await fetch('/scan')).json();
nets.innerHTML='<option value="">Choose a network...</option>'+l.map(n=>`<option value="${n.s.replace(/"/g,'&quot;')}">${n.s} (${n.r} dBm${n.o?', open':''})</option>`).join('');}
catch(e){}sbtn.textContent='Scan';}
async function join(){if(!ssid.value){wmsg.textContent='Enter the network name';return;}
wmsg.textContent='Saving... the display restarts and joins "'+ssid.value+'".';
const f=new URLSearchParams({ssid:ssid.value,pass:pass.value});
try{await fetch('/wifi',{method:'POST',body:f});wmsg.innerHTML='Saved. The display restarts now; its new address is shown on the screen.<br>Reconnect this phone/PC to your WiFi.';}
catch(e){wmsg.textContent='Saved (connection closed while restarting).';}}
function copyCmd(){cmd.select();try{navigator.clipboard.writeText(cmd.value);}catch(e){document.execCommand('copy');}cmsg.textContent='Copied';setTimeout(()=>cmsg.textContent='',2000);}
async function poll(){try{show(await (await fetch('/status')).json())}catch(e){}}
poll();setInterval(poll,3000);scan();
</script></body></html>)HTML";
