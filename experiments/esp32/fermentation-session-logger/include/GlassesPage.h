#pragma once

#include <Arduino.h>

// Da fare una volta sola: tarare i vasi e dire quale sonda sta in quale vaso.
const char GLASSES_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="it">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>FermentLab · tara e sonde</title>
<style>
:root{color-scheme:light dark;--soft:#f1f2ef;--line:#d9dcd5;--dim:#62675f;--ink:#1b1d1a;--bg:#fff}
@media(prefers-color-scheme:dark){:root{--soft:#222520;--line:#363a33;--dim:#a0a69b;--ink:#f0f2ec;--bg:#151714}}
*{box-sizing:border-box}body{margin:0 auto;max-width:560px;padding:20px 18px 48px;background:var(--bg);color:var(--ink);font:18px/1.4 system-ui,sans-serif}
a{color:inherit}h1{font-size:24px}h2{font-size:22px;margin:34px 0 4px}p{margin:8px 0}.dim{color:var(--dim);font-size:16px}
button{font:inherit;color:inherit;background:var(--soft);border:0;border-radius:14px;min-height:56px;padding:6px 14px;cursor:pointer}button:disabled{opacity:.4}
.main{width:100%;background:var(--ink);color:var(--bg);font-weight:700;margin:10px 0}
.row{display:flex;justify-content:space-between;gap:12px;padding:8px 0;border-bottom:1px solid var(--line)}
.pick{display:flex;flex-wrap:wrap;gap:8px}.pick button{flex:1}.pick button[aria-pressed=true]{background:var(--ink);color:var(--bg);font-weight:700}
#msg{position:sticky;top:0;background:var(--bg);padding:10px 0;font-weight:700;min-height:46px}
</style>
</head>
<body>
<p><a href="/">← Torna alle prove</a></p>
<h1>Tara e sonde</h1>
<p><b>Tara.</b> Vaso vuoto, un foglio di carta tagliato a misura sul fondo, sensore al suo posto. Tocca “Tara”.</p>
<p><b>Sonde.</b> Tieni in mano la sonda di un vaso: dopo un po’ la sua temperatura sale. Nel riquadro di quel vaso tocca quella che sale.</p>
<div id="msg" role="status">Misuro…</div>
<div id="list"></div>
<script>
const $=id=>document.getElementById(id),el=(t,c,x)=>{const e=document.createElement(t);if(c)e.className=c;if(x!=null)e.textContent=x;return e};
const n=(v,u)=>v===null?'manca':String(v).replace('.',',')+u;
let busy=false,timer;
async function api(p,m='GET'){const r=await fetch(p,{method:m,cache:'no-store'}),j=await r.json();if(j.ok===false)throw Error(j.message);return j}
async function act(path){if(busy)return;busy=true;clearTimeout(timer);$('msg').textContent='Un attimo…';for(const b of document.querySelectorAll('button'))b.disabled=true;
  try{$('msg').textContent=(await api(path,'POST')).message}catch(e){$('msg').textContent=e.message}busy=false;clearTimeout(timer);loop(true)}
function render(d){const box=$('list');box.replaceChildren();d.vasi.forEach((v,i)=>{const g=i+1;box.append(el('h2','',d.vasi.length>1?'Vaso '+g:'Vaso'));
  const row=(a,b)=>{const r=el('div','row');r.append(el('span','',a),el('b','',b));box.append(r)};
  row('Altezza impasto',v.sensore?n(v.altezza,' mm'):'sensore non trovato');row('Distanza misurata',n(v.distanza,' mm'));row('Ambiente',n(v.ambiente,'°'));
  const t=el('button','main',v.tarato?'Tara di nuovo':'Tara');t.disabled=!v.sensore||v.attiva;t.onclick=()=>act('/api/tara?vaso='+g);box.append(t);
  box.append(el('div','dim',v.attiva?'Prova in corso: niente tara adesso.':v.tarato?'Tarato.':'Mai tarato.'),el('p','','Sonda nell’impasto'));
  const p=el('div','pick');d.sonde.forEach((s,k)=>{const b=el('button','',n(s.gradi,'°'));b.setAttribute('aria-pressed',v.sonda===k);b.onclick=()=>act('/api/sonda?vaso='+g+'&sonda='+k);p.append(b)});
  box.append(d.sonde.length?p:el('div','dim','Nessuna sonda trovata.'))})}
async function loop(keep){try{const d=await api('/api/sensori');if(!busy){render(d);if(!keep)$('msg').textContent=''}}catch(e){if(!busy)$('msg').textContent='Non raggiungo la scheda.'}if(!busy)timer=setTimeout(loop,4000)}
loop();
</script>
</body></html>
)HTML";
