#pragma once

#include <Arduino.h>

// I dati grezzi sulla microSD, da scaricare senza aprire la scatola.
const char CARD_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="it">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>FermentLab · dati</title>
<style>
:root{color-scheme:light dark;--soft:#f1f2ef;--line:#d9dcd5;--dim:#62675f;--ink:#1b1d1a;--bg:#fff}
@media(prefers-color-scheme:dark){:root{--soft:#222520;--line:#363a33;--dim:#a0a69b;--ink:#f0f2ec;--bg:#151714}}
*{box-sizing:border-box}body{margin:0 auto;max-width:560px;padding:20px 18px 48px;background:var(--bg);color:var(--ink);font:18px/1.4 system-ui,sans-serif}
a{color:inherit}h1{font-size:24px}.dim{color:var(--dim);font-size:16px}
button{font:inherit;font-weight:700;width:100%;min-height:64px;border:0;border-radius:14px;background:var(--ink);color:var(--bg);margin:16px 0;cursor:pointer}button:disabled{opacity:.4}
.file{display:flex;justify-content:space-between;gap:12px;padding:14px 0;border-bottom:1px solid var(--line)}.file span{white-space:nowrap}
#msg{min-height:26px;font-weight:600}
</style>
</head>
<body>
<p><a href="/">← Torna alle prove</a></p>
<h1>Dati sulla microSD</h1>
<div id="state">Leggo la card…</div>
<div id="nas" class="dim"></div>
<button id="all" hidden>Scarica tutto</button>
<div id="msg" role="status"></div>
<div id="list"></div>
<script>
const $=id=>document.getElementById(id),el=(t,c,x)=>{const e=document.createElement(t);if(c)e.className=c;if(x!=null)e.textContent=x;return e};
const url=n=>'/api/card/file?nome='+encodeURIComponent(n),kb=b=>Math.max(1,Math.round(b/1024))+' KB';
let files=[];
const T=Array.from({length:256},(_,n)=>{for(let k=0;k<8;k++)n=n&1?0xEDB88320^n>>>1:n>>>1;return n>>>0});
const crc=d=>{let c=~0;for(const b of d)c=T[(c^b)&255]^c>>>8;return~c>>>0};
// Zip senza compressione, fatto nel telefono: la scheda manda solo i file.
function zip(list){const parts=[],dir=[];let at=0;
  const head=(sig,f,extra)=>{const b=new DataView(new ArrayBuffer(sig===0x04034b50?30:46));let o=0;const s=v=>{b.setUint16(o,v,true);o+=2},l=v=>{b.setUint32(o,v,true);o+=4};
    l(sig);if(extra!==undefined)s(20);s(20);s(0x800);s(0);s(f.time);s(f.date);l(f.crc);l(f.data.length);l(f.data.length);s(f.name.length);s(0);if(extra!==undefined){s(0);s(0);s(0);l(0);l(extra)}return new Uint8Array(b.buffer)};
  for(const{nome,data}of list){const m=nome.match(/^(\d+)-(\d+)-(\d+)_(\d\d)(\d\d)(\d\d)/)||[0,1980,1,1,0,0,0],n=m.map(Number);
    const f={name:new TextEncoder().encode(nome),data,crc:crc(data),time:n[4]<<11|n[5]<<5|n[6]>>1,date:n[1]-1980<<9|n[2]<<5|n[3]};
    dir.push(head(0x02014b50,f,at),f.name);const h=head(0x04034b50,f);parts.push(h,f.name,data);at+=h.length+f.name.length+data.length}
  const size=dir.reduce((a,b)=>a+b.length,0),e=new DataView(new ArrayBuffer(22));e.setUint32(0,0x06054b50,true);e.setUint16(8,list.length,true);e.setUint16(10,list.length,true);e.setUint32(12,size,true);e.setUint32(16,at,true);
  return new Blob([...parts,...dir,new Uint8Array(e.buffer)],{type:'application/zip'})}
$('all').onclick=async()=>{$('all').disabled=true;const got=[];try{for(const[i,f]of files.entries()){$('msg').textContent='Scarico '+(i+1)+' di '+files.length+'…';
    let r;for(let k=0;;k++){try{r=await fetch(url(f.nome),{cache:'no-store'});if(!r.ok)throw 0;got.push({nome:f.nome,data:new Uint8Array(await r.arrayBuffer())});break}catch(e){if(k===2)throw Error('Non riesco a leggere '+f.nome+'.');await new Promise(z=>setTimeout(z,1500))}}}
  const a=el('a');a.href=URL.createObjectURL(zip(got));a.download='fermentlab-'+new Date().toISOString().slice(0,10)+'.zip';document.body.append(a);a.click();a.remove();$('msg').textContent='Fatto: '+got.length+' file in uno zip.'}
  catch(e){$('msg').textContent=e.message}$('all').disabled=false};
async function load(){let d;try{d=await(await fetch('/api/card',{cache:'no-store'})).json()}catch(e){$('state').textContent='Non raggiungo la scheda.';return}
  $('state').textContent=d.card?'Card a posto, '+(d.liberi_mb>2048?Math.round(d.liberi_mb/1024)+' GB':d.liberi_mb+' MB')+' liberi.':'MicroSD non trovata. La cerco di nuovo ogni minuto; intanto le prove restano nella memoria interna.';
  $('nas').textContent=!d.influx?'NAS non configurato.':d.da_inviare?d.da_inviare+' misure da mandare al NAS: partono da sole appena lo raggiungo.':'NAS aggiornato.';
  files=d.file.sort((a,b)=>a.nome<b.nome?1:-1);$('all').hidden=!files.length;$('list').replaceChildren(...files.map(f=>{const r=el('div','file'),a=el('a','',f.nome.replace(/^(\d+)-(\d+)-(\d+)_(\d\d)(\d\d)\d\d_vaso(\d).*/,'$3.$2.$1 $4:$5 · vaso $6'));a.href=url(f.nome);a.download=f.nome;r.append(a,el('span','dim',kb(f.byte)));return r}))}
load();
</script>
</body></html>
)HTML";
