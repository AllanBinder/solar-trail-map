// The update-mode web page (served at "/"). Plain HTML + JS, no external
// files, works on a phone. Everything it does goes through the same /api/*
// endpoints that curl and tools/slate_update.py use (README "Update over
// WiFi"). The browser asks for the login once (HTTP Basic, user "slate",
// password = device password, the 8-letter word on the slate's screen) and
// sends it with every request after that.
#pragma once

static const char kUpdatePage[] = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Trail Slate update</title>
<style>
body{font-family:system-ui,sans-serif;margin:0 auto;max-width:640px;padding:12px 16px;color:#111;background:#fff}
h1{font-size:1.3em;margin:.2em 0}h2{font-size:1.05em;margin:1.2em 0 .4em;border-bottom:1px solid #999}
table{border-collapse:collapse;width:100%}td{padding:4px 2px;border-bottom:1px solid #ddd;word-break:break-all}
button,input[type=submit]{font-size:1em;padding:6px 12px;margin:2px 0}input{font-size:1em;max-width:100%}
.warn{background:#fff3c4;border:2px solid #c90;padding:8px;margin:8px 0}.bad{color:#a00}
#log{white-space:pre-wrap;background:#f2f2f2;padding:8px;min-height:2em;font-family:monospace;font-size:.9em}
.bar{height:10px;background:#ddd}.bar div{height:10px;background:#333;width:0}
small{color:#555}
</style></head><body>
<h1>Trail Slate update</h1>
<div id="fw">Loading...</div>
<div id="trial" class="warn" style="display:none"><b>This firmware is on trial.</b> It is kept only when you press
the button below; otherwise the slate goes back to the previous firmware (B button, restart, or timeout).<br>
<span id="arm">First let go of all buttons, then hold <b>UP + DOWN</b> together on the slate for 2 seconds. That proves the buttons work
(they are the way back into update mode on a sealed slate). This page notices it by itself.</span><br>
<button id="keep" disabled onclick="post('/api/confirm')">Keep this firmware</button></div>
<div id="log"></div>
<div class="bar"><div id="prog"></div></div>

<h2>Map packs and trails</h2>
<div id="fs"></div>
<table id="files"></table>
<p><input type="file" id="file" accept=".tpk,.gpx"><br>
<label><input type="checkbox" id="replace"> delete the old file of the same name first (needed when there is not
room for both)</label><br>
<button onclick="upFile()">Upload map or trail</button><br>
<small>.tpk goes to /maps, .gpx to /trails. A big pack cannot sit next to its replacement: delete the old one first,
or tick the box.</small></p>

<h2>Firmware</h2>
<p><input type="file" id="fwfile" accept=".bin"><br>
MD5 (optional): <input id="md5" size="34" placeholder="32 hex digits"><br>
<button onclick="upFw()">Upload firmware</button><br>
<small>Use .pio/build/s3zero/firmware.bin. The slate checks the image, restarts into it on trial, and you then
keep it here.</small></p>

<h2>WiFi networks (optional)</h2>
<p id="wifi"></p>
<table id="nets"></table>
<form onsubmit="saveWifi();return false">
Network name: <input id="ssid" maxlength="32"><br>
Password: <input id="pass" type="password" maxlength="63"><br>
<input type="submit" value="Save network"> <button type="button"
 onclick="if(confirm('Forget all saved networks?'))post('/api/wifi','clear=1')">Forget all</button>
</form>
<small>Up to 5 networks (for example a phone hotspot, home and work). When update mode starts the slate joins the
saved one with the strongest signal (and is then also at http://trail-slate.local). Its own hotspot stays on as
well. Saving a name that is already there changes its password; a sixth network replaces the oldest. Changes are
used from the next time update mode starts.</small>

<h2>Finish</h2>
<button onclick="if(confirm('Leave update mode and restart?'))post('/api/restart')">Restart (leave update mode)</button>
<p><small>Emergency only: erase every map and trail and format the storage.</small><br>
<button onclick="if(prompt('Type FORMAT to erase all maps and trails')==='FORMAT')post('/api/format','really=yes')">Format storage</button></p>

<script>
var I={};
function $(i){return document.getElementById(i)}
function log(t,bad){$('log').textContent=t;$('log').className=bad?'bad':''}
function kb(n){return (n/1024).toFixed(0)+' KB'}
function load(){
 return fetch('/api/info').then(function(r){if(!r.ok)throw r.status;return r.json()}).then(function(j){
  I=j;
  $('fw').innerHTML='Firmware <b>'+j.version+'</b>, built '+j.build+', running '+j.slot+
   ' <small>(slot '+kb(j.slotSize)+')</small>';
  $('trial').style.display=j.trial?'block':'none';
  $('keep').disabled=!j.armed;
  $('arm').innerHTML=j.armed?'Buttons OK. Press <b>Keep this firmware</b> to keep it.':$('arm').innerHTML;
  // Only while a trial waits for the buttons: look again every 3 s (the trial ends by itself after 10 min).
  clearTimeout(window.armT);if(j.trial&&!j.armed)window.armT=setTimeout(load,3000);
  if(j.fs.mounted)$('fs').textContent='Storage: '+kb(j.fs.used)+' used of '+kb(j.fs.total)+', '+kb(j.fs.free)+' free';
  else $('fs').innerHTML='<span class="bad">Storage '+(j.fs.skippedAfterCrash?'skipped because the last mount crashed':
   'not mounted')+'. Firmware upload still works; Format (below) makes it usable again.</span>';
  if(j.display!='ok')$('fs').innerHTML+='<br><span class="bad">Screen: '+j.display+'</span>';
  var t=$('files');t.innerHTML='';
  j.files.forEach(function(f){var r=t.insertRow();r.insertCell().textContent=f.path;
   r.insertCell().textContent=kb(f.size);var b=document.createElement('button');b.textContent='Delete';
   b.onclick=function(){if(confirm('Delete '+f.path+'?'))post('/api/delete','path='+encodeURIComponent(f.path))};
   r.insertCell().appendChild(b)});
  if(!j.files.length)t.innerHTML='<tr><td>No maps or trails</td></tr>';
  var sv=j.wifi.saved||[],n=$('nets');n.innerHTML='';
  $('wifi').textContent=(j.wifi.joined?'Joined now: '+j.wifi.joined+' ('+j.wifi.ip+'). ':'Not joined to a network (hotspot only). ')+
   'Saved: '+sv.length+' of '+(j.wifi.savedMax||5)+'.';
  sv.forEach(function(s){var r=n.insertRow();r.insertCell().textContent=s+(s==j.wifi.joined?' (joined now)':'');
   var b=document.createElement('button');b.textContent='Forget';
   b.onclick=function(){if(confirm('Forget '+s+'?'))post('/api/wifi','forget='+encodeURIComponent(s))};
   r.insertCell().appendChild(b)});
 }).catch(function(e){$('fw').textContent='Cannot reach the slate ('+e+').'})}
function post(u,body){
 log('Working...');
 return fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:body||''})
  .then(function(r){return r.text().then(function(t){log(t,!r.ok);load()})})
  .catch(function(e){log('Request failed: '+e,true)})}
function send(u,file,hdr,done){
 var x=new XMLHttpRequest();x.open('POST',u);
 for(var h in hdr)x.setRequestHeader(h,hdr[h]);
 x.upload.onprogress=function(e){if(e.lengthComputable)$('prog').style.width=(100*e.loaded/e.total)+'%'};
 x.onload=function(){$('prog').style.width='0';log(x.responseText,x.status!=200);if(done)done(x.status==200);else load()};
 x.onerror=function(){$('prog').style.width='0';log('Upload failed (connection lost).',true)};
 x.setRequestHeader('Content-Type','application/octet-stream');x.send(file)}
function upFile(){
 var f=$('file').files[0];if(!f){log('Choose a .tpk or .gpx file first.',true);return}
 if(!/^[A-Za-z0-9_][A-Za-z0-9._-]{0,26}\.(tpk|gpx)$/.test(f.name)){
  log('Rename the file first: letters, digits, - _ . only, ending in .tpk or .gpx, under 32 characters.',true);return}
 log('Uploading '+f.name+' ('+kb(f.size)+')...');
 send('/api/upload',f,{'X-Name':f.name,'X-Replace':$('replace').checked?'1':'0'})}
function upFw(){
 var f=$('fwfile').files[0];if(!f){log('Choose firmware.bin first.',true);return}
 var m=$('md5').value.trim();log('Uploading firmware ('+kb(f.size)+')...');
 var h={};if(m)h['X-MD5']=m;
 send('/api/firmware',f,h,function(ok){if(ok)waitBack(0)})}
function waitBack(n){
 if(n>60){log('The slate did not come back after 3 minutes. If it went back to the old firmware, check its screen.',true);return}
 setTimeout(function(){fetch('/api/info').then(function(r){
  if(r.status==401)throw 'login';return r.json()}).then(function(j){
  // A freshly written firmware always starts on trial; until then this is still the old one restarting.
  if(!j.trial&&n<12){waitBack(n+1);return}
  load();
  log(j.trial?'New firmware '+j.version+' is running on trial. Hold UP + DOWN on the slate for 2 s, then press "Keep this firmware".':
   'The slate runs '+j.version+' and is not on trial: the new firmware was not applied or was rolled back.',!j.trial)})
  .catch(function(e){if(e==='login'){log('The slate answers but asks for a different login: the new firmware has a new password. '+
   'Read it off the slate\'s screen, reload this page and log in with it (user slate), then keep the firmware.',true);return}
   waitBack(n+1)})},3000)}
function saveWifi(){post('/api/wifi','ssid='+encodeURIComponent($('ssid').value)+'&pass='+encodeURIComponent($('pass').value))}
load();
</script></body></html>
)HTML";
