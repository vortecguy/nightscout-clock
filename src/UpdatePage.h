// The /update page. It lives in the firmware rather than on the file system, so it still works when
// the web pages there are missing or broken.
#ifndef UPDATEPAGE_H
#define UPDATEPAGE_H

#include <pgmspace.h>

static const char UPDATE_PAGE_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Firmware update · Nightscout Clock</title>
<style>
:root{color-scheme:dark;--bg:#051424;--card:#0d1c2d;--line:#273647;--text:#d4e4fa;--muted:#8d90a0;--blue:#2563eb;--cyan:#4cd7f6;--green:#4edea3;--amber:#fbbf24;--red:#f87171}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--text);font:14px/20px system-ui,-apple-system,"Segoe UI",Roboto,sans-serif}
main{max-width:560px;margin:0 auto;padding:20px 16px 40px;display:grid;gap:16px}
h1{font-size:20px;line-height:28px;margin:0}h2{font-size:16px;margin:0 0 8px}a{color:var(--cyan)}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:20px}
dl{display:grid;grid-template-columns:auto 1fr;gap:4px 16px;margin:0}dt{color:var(--muted)}dd{margin:0;font-family:ui-monospace,monospace}
p{margin:8px 0 0}.muted{color:var(--muted)}.ok{color:var(--green)}.warn{color:var(--amber)}.bad{color:var(--red)}
button{font:inherit;font-weight:600;border:0;border-radius:8px;padding:10px 16px;background:var(--blue);color:#fff;cursor:pointer;margin-top:12px}
button:disabled{opacity:.5;cursor:default}input[type=file]{margin-top:12px;max-width:100%}
progress{width:100%;height:10px;margin-top:12px}[hidden]{display:none!important}
</style></head><body><main>
<div><h1>Firmware update</h1><p class="muted"><a href="/">Back to the settings</a></p></div>

<section class="card"><h2>This clock</h2>
<dl><dt>Version</dt><dd id="cur">…</dd><dt>Program slot</dt><dd id="slot">…</dd></dl>
<p id="state" class="muted"></p></section>

<section class="card"><h2>Newest release</h2>
<p id="feed" class="muted">Checking…</p>
<button id="dl" type="button" hidden>Download and install</button></section>

<section class="card"><h2>Automatic updates</h2>
<label><input id="auto" type="checkbox"> Install new releases by itself</label>
<p class="muted">The clock checks a minute and a half after it starts and once a day, and installs a newer
release on its own. If the new version doesn't work, it goes back and doesn't try that one again.</p>
<p><label>Daily check at <select id="hour"></select></label></p>
<button id="check" type="button">Check now</button>
<p id="autoState" class="muted"></p></section>

<section class="card"><h2>Install a file</h2>
<p class="muted">Pick the update file, <b>nightscout-clock-…-update.bin</b>. The settings are kept.</p>
<input id="file" type="file" accept=".bin"><br><button id="up" type="button" disabled>Install this file</button></section>

<section class="card" id="work" hidden><h2>Installing</h2>
<p id="msg"></p><progress id="bar" max="100" value="0"></progress></section>
</main>
<script>
const $=id=>document.getElementById(id);let fw=null,latest=null;
// The clock answers 503 for a few seconds while it reads glucose: ask again.
async function cfetch(u,o){for(let i=0;;i++){const r=await fetch(u,o);if(r.status!=503||i>=8)return r;await new Promise(t=>setTimeout(t,1000))}}
const RESULT={up_to_date:"Up to date",installed:"Installed",skipped:"Skipped",feed_error:"Could not read the release list",download_error:"Download failed"};
for(let h=-1;h<24;h++){const o=document.createElement("option");o.value=h;
  o.textContent=h<0?"never (only after starting)":new Date(2000,0,1,h).toLocaleTimeString([],{hour:"numeric"});$("hour").append(o)}
function showAuto(a){
  if(!a)return;$("auto").checked=a.enabled;$("hour").value=a.hour;$("hour").disabled=!a.enabled;
  const ago=s=>s<120?s+" s ago":s<7200?Math.round(s/60)+" min ago":Math.round(s/3600)+" h ago";
  $("autoState").textContent=a.installing!=null?"Installing… "+a.installing+"%":a.checking?"Checking…":a.result?"Last check "+ago(a.checkedSecondsAgo)+": "+(RESULT[a.result]||a.result)+(a.detail?" ("+a.detail+")":"")+".":"Not checked since the clock started.";
}
async function setAuto(q){
  const r=await cfetch("/api/firmware/auto?"+q,{method:"POST"});
  if(r.status==401){$("autoState").className="bad";$("autoState").textContent="Unlock the settings first, on the settings page.";return null}
  $("autoState").className="muted";const f=await r.json();showAuto(f.auto);return f;
}
$("auto").onchange=()=>setAuto("enabled="+($("auto").checked?1:0));
$("hour").onchange=()=>setAuto("hour="+$("hour").value);
$("check").onclick=async()=>{
  if(!await setAuto("check=1"))return;$("check").disabled=true;
  const t0=Date.now();
  const poll=async()=>{try{const f=await (await cfetch("/api/firmware",{cache:"no-store"})).json();showAuto(f.auto);
    if(f.build!=fw.build){$("check").disabled=false;waitForRestart(fw.build);return}
    if(!f.auto.checking&&f.auto.checkedSecondsAgo<30){$("check").disabled=false;return}}catch(e){if(fw){$("check").disabled=false;waitForRestart(fw.build);return}}
    if(Date.now()-t0<180000)setTimeout(poll,2000);else $("check").disabled=false};
  setTimeout(poll,2000);
};
const label=f=>f.version+" build "+f.build;
async function load(){
  fw=await (await cfetch("/api/firmware",{cache:"no-store"})).json();
  $("cur").textContent=label(fw);$("slot").textContent=fw.slot;showAuto(fw.auto);
  $("state").className=fw.lastUpdateFailed?"warn":fw.trial?"warn":"muted";
  $("state").textContent=fw.lastUpdateFailed?"The last update did not work, so the clock went back to this version.":
    fw.trial?"This version is on trial until it reads glucose; otherwise the clock goes back to the previous one within 10 minutes.":"";
}
async function checkFeed(){
  try{
    latest=await (await fetch(fw.feed+"latest.json?t="+Date.now(),{cache:"no-store"})).json();
    const newer=latest.build>fw.build;
    $("feed").className=newer?"":"muted";
    $("feed").textContent=newer?"Version "+label(latest)+" is available.":"This clock has the newest release ("+label(latest)+").";
    $("dl").hidden=!newer;
  }catch(e){$("feed").className="warn";$("feed").textContent="Could not reach the release list. You can still install a file below."}
}
// The same checks the clock makes, so a wrong file is turned away before it is sent.
function check(b){
  if(b.length<48)return"The file is too short to be firmware.";
  if(b[0]==0x1f&&b[1]==0x8b)return"This is a compressed file. Use the plain .bin file.";
  if(b[0]==0xff)return"This is the complete USB image. Use the update file (…-update.bin) instead.";
  if(b[0]!=0xe9||b[32]!=0x32||b[33]!=0x54||b[34]!=0xcd||b[35]!=0xab)return"This is not ESP32 firmware.";
  if((b[12]|(b[13]<<8))!=0)return"This firmware is for a different chip.";
  if(b.length>fw.maxSize)return"The file is larger than the clock's program slot.";
  return"";
}
function say(t,c){$("work").hidden=false;$("msg").className=c||"";$("msg").textContent=t}
function busy(on){$("dl").disabled=$("up").disabled=$("file").disabled=on}
function send(buf,md5){
  const bad=check(new Uint8Array(buf));
  if(bad){say(bad,"bad");return}
  busy(true);say("Sending the firmware. Keep this page open.");
  const x=new XMLHttpRequest(),fd=new FormData();fd.append("firmware",new Blob([buf]),"firmware.bin");
  x.open("POST","/api/update?size="+buf.byteLength+(md5?"&md5="+md5:""));
  x.upload.onprogress=e=>{if(e.lengthComputable)$("bar").value=Math.round(e.loaded*100/e.total)};
  x.onload=()=>{
    if(x.status==200){$("bar").value=100;waitForRestart(fw.build);return}
    busy(false);
    if(x.status==401){say("Unlock the settings first: open the settings page, unlock it, then come back.","bad");return}
    let m="The clock turned the file down.";try{m=JSON.parse(x.responseText).message||m}catch(e){}
    say(m,"bad");
  };
  x.onerror=()=>{busy(false);say("The connection to the clock broke off. Nothing was changed; try again.","bad")};
  x.send(fd);
}
function waitForRestart(oldBuild){
  say("Written. The clock is restarting into the new version…");
  const t0=Date.now();let seenDown=false;
  const poll=async()=>{
    try{
      const f=await (await cfetch("/api/firmware",{cache:"no-store"})).json();
      if(f.auto&&f.auto.installing!=null){say("Installing… "+f.auto.installing+"%");$("bar").value=f.auto.installing;setTimeout(poll,2000);return}
      if(seenDown&&f.build==oldBuild&&f.auto&&f.auto.result=="download_error"){fw=f;await load();say("The download failed ("+f.auto.detail+"). Nothing was changed.","bad");busy(false);return}
      if(f.build!=oldBuild||seenDown){
        fw=f;await load();await checkFeed();
        if(f.lastUpdateFailed&&f.build==oldBuild){say("The new version did not start, so the clock went back to this one.","bad");busy(false);return}
        if(f.trial){say("Installed "+label(f)+". It is on trial until it reads glucose…","warn");setTimeout(poll,5000);return}
        say("Installed "+label(f)+". It is reading glucose and is kept.","ok");busy(false);return;
      }
    }catch(e){seenDown=true}
    if(Date.now()-t0>15*60*1000){say("The clock has not come back. Check that it has power and WiFi.","bad");busy(false);return}
    setTimeout(poll,2000);
  };
  setTimeout(poll,3000);
}
$("file").onchange=()=>{$("up").disabled=!$("file").files.length};
$("up").onclick=async()=>{const f=$("file").files[0];if(f)send(await f.arrayBuffer())};
$("dl").onclick=async()=>{
  busy(true);say("Downloading "+label(latest)+"…");
  try{
    const r=await fetch(fw.feed+latest.file,{cache:"no-store"});if(!r.ok)throw 0;
    const buf=await r.arrayBuffer();
    if(latest.size&&buf.byteLength!=latest.size)throw 0;
    send(buf,latest.md5);
  }catch(e){busy(false);say("The download failed. Try again, or install a file below.","bad")}
};
load().then(checkFeed).catch(()=>{$("cur").textContent="?";say("Could not read the clock's firmware details.","bad")});
</script></body></html>)HTML";

#endif  // UPDATEPAGE_H
