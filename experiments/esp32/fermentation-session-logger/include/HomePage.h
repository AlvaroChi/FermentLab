#pragma once

#include <Arduino.h>

// La pagina del fornaio: un numero grande, una frase, una curva.
const char HOME_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="it">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>FermentLab</title>
<style>
:root{color-scheme:light dark;--bg:#fff;--soft:#f1f2ef;--ink:#1b1d1a;--dim:#62675f;--line:#d9dcd5;--hot:#c4371b;--cold:#2a6fa8;--band:#dcebf7;--b2:#6b7a2a;--b3:#8a4b9b}
@media(prefers-color-scheme:dark){:root{--bg:#151714;--soft:#222520;--ink:#f0f2ec;--dim:#a0a69b;--line:#363a33;--hot:#ff7a59;--cold:#79b8ea;--band:#1d3243;--b2:#b9cc62;--b3:#d197e0}}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--ink);font:18px/1.4 system-ui,sans-serif;-webkit-tap-highlight-color:transparent}
main{max-width:560px;margin:0 auto;padding:20px 18px 48px}
[hidden]{display:none!important}
h1{font-size:24px;margin:0 0 14px}h2{font-size:18px;margin:36px 0 4px}
.dim{color:var(--dim);font-size:16px}
#growth{font-size:clamp(88px,30vw,150px);font-weight:750;line-height:1;letter-spacing:-.05em;margin:18px 0 8px;font-variant-numeric:tabular-nums}
#growth.cold{color:var(--cold)}#growth.hot{color:var(--hot)}
#sentence{font-size:23px;font-weight:600;line-height:1.25;margin-bottom:20px}
svg{display:block;width:100%;height:auto;margin:6px 0}svg text{fill:var(--dim);font-size:13px}
.row{display:flex;justify-content:space-between;gap:12px;padding:10px 0;border-bottom:1px solid var(--line)}
.row b{white-space:nowrap}.cold{color:var(--cold)}
button{font:inherit;color:inherit;background:var(--soft);border:0;border-radius:14px;min-height:60px;cursor:pointer}
button:disabled{opacity:.4}
.main{width:100%;min-height:76px;font-size:23px;font-weight:700;background:var(--ink);color:var(--bg);margin-top:24px}
.main.sure{background:var(--hot);color:var(--bg)}
label,.label{display:block;font-weight:600;margin:20px 0 6px}
input{font:inherit;color:inherit;width:100%;height:60px;border:1px solid var(--line);border-radius:14px;background:var(--bg);padding:0 14px}
.step{display:grid;grid-template-columns:76px 1fr 76px;gap:8px}.step button{font-size:30px}.step input{text-align:center;font-size:24px;font-weight:700}
.pick{display:grid;grid-template-columns:repeat(4,1fr);gap:6px}.pick button{font-size:16px;padding:0 2px}
.pick button[aria-pressed=true]{background:var(--ink);color:var(--bg);font-weight:700}
summary{padding:18px 0 0;color:var(--dim);cursor:pointer}
.past{display:block;width:100%;text-align:left;background:none;border-radius:0;border-bottom:1px solid var(--line);padding:12px 0}
.past b{display:block}.past i{display:inline-block;width:14px;height:14px;border-radius:50%;border:2px solid var(--dim);margin-right:9px;vertical-align:-1px}
.del{min-height:44px;padding:0 16px;margin:8px 0;color:var(--hot);font-size:16px}
#msg{color:var(--hot);font-weight:600;min-height:26px;margin-top:12px}
footer{margin-top:36px;font-size:15px}footer a{color:var(--dim);margin-right:18px}
</style>
</head>
<body><main>

<section id="live" hidden>
  <h1 id="title"></h1>
  <div id="recipe" class="dim"></div>
  <div id="growth">…</div>
  <div id="sentence"></div>
</section>

<section id="setup" hidden>
  <h1>Nuova prova</h1>
  <label for="flour">Farina</label>
  <input id="flour" maxlength="55" list="flours" autocomplete="off" placeholder="es. Caputo Nuvola"><datalist id="flours"></datalist>
  <label for="water">Acqua %</label>
  <div class="step"><button data-for="water" data-d="-1" aria-label="meno acqua">−</button><input id="water" inputmode="decimal"><button data-for="water" data-d="1" aria-label="più acqua">+</button></div>
  <div class="label">Lievito</div>
  <div class="pick" id="type"><button data-t="fresh">Fresco</button><button data-t="dry">Secco</button><button data-t="sourdough">Madre</button><button data-t="none">Niente</button></div>
  <div id="yeastBox"><label for="yeast">Lievito % sulla farina</label>
  <div class="step"><button data-for="yeast" data-d="-1" aria-label="meno lievito">−</button><input id="yeast" inputmode="decimal"><button data-for="yeast" data-d="1" aria-label="più lievito">+</button></div></div>
  <label for="auto">Autolisi, minuti</label>
  <div class="step"><button data-for="auto" data-d="-1" aria-label="meno autolisi">−</button><input id="auto" inputmode="numeric"><button data-for="auto" data-d="1" aria-label="più autolisi">+</button></div>
  <details><summary>Nome e note</summary>
    <label for="name">Nome</label><input id="name" maxlength="36" autocomplete="off">
    <label for="notes">Note</label><input id="notes" maxlength="110" autocomplete="off">
  </details>
</section>

<div id="msg" role="status"></div>
<button id="start" class="main" hidden>Inizia</button>

<div id="chart"></div>
<div id="phases"></div>
<div id="dough" class="dim"></div>
<button id="stop" class="main" hidden>Fine prova</button>

<section id="pastBox" hidden>
  <h2>Prove fatte</h2>
  <div class="dim">Toccane una o più per confrontarle. Tratteggio = in frigo.</div>
  <div id="past"></div>
</section>

<footer><a href="/settings">Impostazioni</a><a href="/tecnica">Pagina tecnica</a></footer>
</main>
<script>
const $=id=>document.getElementById(id);
const TYPES={fresh:'lievito fresco',dry:'lievito secco',sourdough:'lievito madre',none:'senza lievito'};
const YEAST=[.01,.02,.03,.05,.07,.1,.15,.2,.3,.4,.5,.7,1,1.5,2,3,5,10,15,20,25,30,40];
const COLORS=['--ink','--b2','--b3'];
let now=null,past=[],shown=new Map(),type='fresh',filled=false,busy=false,armed=0;

async function api(path,method='GET',body){
  const c=new AbortController(),t=setTimeout(()=>c.abort(),8000);
  try{const r=await fetch(path,{method,cache:'no-store',signal:c.signal,body:body&&JSON.stringify(body)});
    const j=await r.json();if(!r.ok||j.ok===false)throw Error(j.message||'Errore '+r.status);return j}
  catch(e){throw e.name==='AbortError'||e instanceof TypeError?Error('Non raggiungo la scheda.'):e}
  finally{clearTimeout(t)}
}
const it=n=>String(n).replace('.',',');
const num=id=>Number($(id).value.trim().replace(',','.')||NaN);
const pct=n=>(n>0?'+':n<0?'−':'')+Math.abs(Math.round(n))+'%';
function dur(m){const s=m>=600?60:5;m=Math.round(m/s)*s;const h=Math.floor(m/60),r=m%60;return !h?r+'\u00a0min':!r?h+'\u00a0h':h+'\u00a0h\u00a0'+String(r).padStart(2,'0')}
const day=id=>new Date(id*1000).toLocaleDateString('it-IT',{day:'numeric',month:'short'});
const title=t=>t.ricetta.nome||t.ricetta.farina||'Prova del '+day(t.id);
function details(t){const r=t.ricetta,p=[];if(r.nome&&r.farina)p.push(r.farina);p.push('acqua '+it(r.acqua)+'%');
  p.push(r.tipo_lievito==='none'?TYPES.none:TYPES[r.tipo_lievito]+' '+it(r.lievito)+'%');
  if(r.autolisi)p.push('autolisi '+dur(r.autolisi));if(r.note)p.push(r.note);return p.join(' · ')}

function setType(t){type=t;for(const b of $('type').children)b.setAttribute('aria-pressed',b.dataset.t===t);$('yeastBox').hidden=t==='none'}
function fill(r){$('flour').value=r.farina;$('water').value=it(r.acqua);$('yeast').value=it(r.lievito);$('auto').value=r.autolisi;setType(r.tipo_lievito)}
function step(id,d){const v=num(id)||0;let n;
  if(id==='yeast')n=d>0?YEAST.find(x=>x>v+1e-6)||v:[...YEAST].reverse().find(x=>x<v-1e-6)||YEAST[0];
  else n=Math.max(0,v+d*(id==='auto'?10:1));
  $(id).value=it(n)}

function draw(list){
  const box=$('chart');box.replaceChildren();
  list=list.filter(x=>x.t.curva&&x.t.curva.some(v=>v!==null));if(!list.length)return;
  const W=360,H=230,L=30,B=24,T=10,R=6,NS='http://www.w3.org/2000/svg';
  const svg=document.createElementNS(NS,'svg');svg.setAttribute('viewBox','0 0 '+W+' '+H);svg.setAttribute('role','img');svg.setAttribute('aria-label','Crescita nel tempo');
  const add=(n,a,text)=>{const e=document.createElementNS(NS,n);for(const k in a)e.setAttribute(k,a[k]);if(text!=null)e.textContent=text;svg.appendChild(e)};
  let maxT=60,maxG=110;for(const{t}of list){maxT=Math.max(maxT,t.minuti);for(const v of t.curva)if(v>maxG)maxG=v}
  maxG=Math.ceil(maxG*1.05/10)*10;
  const X=m=>L+(W-L-R)*m/maxT,Y=g=>H-B-(H-B-T)*Math.max(0,g)/maxG;
  // Una curva: fascia azzurra dov'era in frigo. Piu' curve: tratteggio in frigo.
  if(list.length===1)for(const p of list[0].t.fasi)if(p.frigo){const x=X(p.da),w=X(p.a)-x;add('rect',{x,y:T,width:w,height:H-B-T,fill:'var(--band)'});if(w>44)add('text',{x:x+7,y:T+17,style:'fill:var(--cold)'},'frigo')}
  for(let g=0;g<=maxG;g+=100){add('line',{x1:L,x2:W-R,y1:Y(g),y2:Y(g),stroke:'var(--line)','stroke-width':g===100?2:1});add('text',{x:L-6,y:Y(g)+4,'text-anchor':'end'},g?'×'+(g/100+1):'0')}
  const h=maxT/60,s=[.5,1,2,3,4,6,12,24].find(x=>h/x<=6)||24;
  for(let k=s;k<=h;k+=s)add('text',{x:X(k*60),y:H-6,'text-anchor':X(k*60)>W-24?'end':'middle'},it(k)+' h');
  [...list].reverse().forEach(({t,color})=>{
    const c=t.curva,smooth=c.map((v,i)=>{if(v===null)return v;const n=c.slice(Math.max(0,i-1),i+2).filter(x=>x!==null);return n.reduce((a,b)=>a+b)/n.length});
    for(const p of t.fasi){let d='',pen=false;smooth.forEach((v,i)=>{const m=Math.min(i*t.passo,t.minuti);if(m<p.da-t.passo||m>p.a)return;if(v===null){pen=false;return}d+=(pen?'L':'M')+X(m).toFixed(1)+' '+Y(v).toFixed(1);pen=true});
      if(d)add('path',{d,fill:'none',stroke:'var('+color+')','stroke-width':2.5,'stroke-linejoin':'round','stroke-dasharray':p.frigo&&list.length>1?'5 4':'none'})}});
  box.appendChild(svg);
}
function phaseRows(t){const box=$('phases');box.replaceChildren();if(!t)return;
  for(const p of t.fasi){const row=document.createElement('div'),a=document.createElement('span'),b=document.createElement('b');row.className='row';
    a.textContent=(p.frigo?'Frigo ':'Fuori ')+dur(p.a-p.da)+(p.gradi===null?'':' a '+Math.round(p.gradi)+'°');if(p.frigo)a.className='cold';
    b.textContent=p.crescita===null?'—':pct(p.crescita);row.append(a,b);box.appendChild(row)}}
function curves(){const list=[];if(now&&now.attiva)list.push({t:now.prova,color:'--hot'});let i=0;
  for(const t of shown.values())if(t)list.push({t,color:COLORS[i++%3]});
  draw(list);phaseRows(list.length===1?list[0].t:now&&now.attiva?now.prova:null)}

function render(){
  const on=now.attiva;$('live').hidden=!on;$('stop').hidden=!on;$('setup').hidden=on;$('start').hidden=on;
  if(on){const t=now.prova,g=$('growth');$('title').textContent=title(t);$('recipe').textContent=details(t);
    g.textContent=now.crescita===null?'…':pct(now.crescita);g.className=now.frigo?'cold':now.crescita>=5?'hot':'';
    $('sentence').textContent=now.frase;$('dough').textContent=now.impasto===null?'':'Impasto adesso '+it(now.impasto)+'°';filled=false}
  else{if(!filled){fill(now.ricetta);filled=true}$('dough').textContent='';$('start').disabled=!!now.blocco}
  if(!busy)$('msg').textContent=!on&&now.blocco||'';
  curves()}
function renderPast(){
  $('pastBox').hidden=!past.length;const box=$('past');box.replaceChildren();
  const flours=[...new Set(past.map(t=>t.ricetta.farina).filter(Boolean))];$('flours').replaceChildren(...flours.map(f=>{const o=document.createElement('option');o.value=f;return o}));
  const order=[...shown.keys()];
  for(const t of past){const b=document.createElement('button'),dot=document.createElement('i'),r=document.createElement('b'),d=document.createElement('span'),k=order.indexOf(t.id);
    b.className='past';b.setAttribute('aria-pressed',k>=0);d.className='dim';if(k>=0){const c='var('+COLORS[k%3]+')';dot.style.background=c;dot.style.borderColor=c}
    r.append(dot,t.risultato);d.textContent=day(t.id)+' · '+(t.ricetta.nome||t.ricetta.farina?title(t)+' · ':'')+details(t);
    b.append(r,d);b.onclick=()=>pick(t.id);box.appendChild(b);
    if(k>=0){const x=document.createElement('button');x.className='del';x.textContent='Elimina';x.onclick=()=>{if(x.dataset.sure)del(t.id);else{x.dataset.sure=1;x.textContent='Sicuro? Tocca ancora'}};box.appendChild(x)}}
}
async function pick(id){
  if(shown.has(id))shown.delete(id);
  else{if(shown.size>=3)shown.delete(shown.keys().next().value);shown.set(id,null);
    try{const t=await api('/api/prove/una?id='+id);if(shown.has(id))shown.set(id,t)}catch(e){shown.delete(id);say(e.message)}}
  renderPast();curves()}
async function del(id){try{await api('/api/prove/una?id='+id,'DELETE');shown.delete(id);await loadPast();curves()}catch(e){say(e.message)}}
const say=t=>{$('msg').textContent=t};
async function loadPast(){past=await api('/api/prove');renderPast()}
async function refresh(){now=await api('/api/prova');render()}
async function act(fn){if(busy)return;busy=true;$('start').disabled=$('stop').disabled=true;say('Un attimo…');
  try{await fn();busy=false;await loadPast()}catch(e){say(e.message)}finally{busy=false;$('start').disabled=!!(now&&now.blocco);$('stop').disabled=false}}
async function until(active){for(let i=0;i<10;i++){await new Promise(r=>setTimeout(r,700));try{await refresh();if(now.attiva===active){say('');return}}catch(e){}}throw Error('La scheda non risponde, riprova.')}

document.addEventListener('click',e=>{const b=e.target.closest('button');if(!b)return;
  if(b.dataset.for)step(b.dataset.for,Number(b.dataset.d));if(b.dataset.t)setType(b.dataset.t)});
$('start').onclick=()=>act(async()=>{
  const r={nome:$('name').value.trim(),farina:$('flour').value.trim(),note:$('notes').value.trim(),acqua:num('water'),tipo_lievito:type,lievito:type==='none'?0:num('yeast'),autolisi:num('auto')||0};
  if(!(r.acqua>=0)||!(r.lievito>=0))throw Error('Ricontrolla acqua e lievito.');
  await api('/api/ricetta','PUT',r);await api('/api/prova/inizia?ora='+Math.floor(Date.now()/1000),'POST');
  shown.clear();$('name').value=$('notes').value='';await until(true);scrollTo(0,0)});
$('stop').onclick=()=>{const b=$('stop');
  if(!armed){b.textContent='Sicuro? Tocca ancora';b.classList.add('sure');armed=setTimeout(()=>{armed=0;b.textContent='Fine prova';b.classList.remove('sure')},4000);return}
  clearTimeout(armed);armed=0;b.textContent='Fine prova';b.classList.remove('sure');
  const id=now.prova.id;act(async()=>{await api('/api/prova/ferma','POST');await until(false);await loadPast();if(past.some(t=>t.id===id)&&!shown.has(id))await pick(id);$('chart').scrollIntoView({block:'center'})})};
async function loop(){if(!busy)try{await refresh();if(!past.loaded){await loadPast();past.loaded=true}}catch(e){say(e.message)}setTimeout(loop,document.hidden?30000:10000)}
loop();
</script>
</body></html>
)HTML";
