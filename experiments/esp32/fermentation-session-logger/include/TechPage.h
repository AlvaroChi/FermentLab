#pragma once

#include <Arduino.h>

// Per quando qualcosa non va: sensori, rete, coda verso InfluxDB.
const char TECH_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="it">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>FermentLab · pagina tecnica</title>
<style>
:root{color-scheme:light dark}
body{font:16px/1.45 system-ui,sans-serif;max-width:560px;margin:0 auto;padding:20px 18px 40px}
button{font:inherit;min-height:52px;padding:0 18px;margin:0 8px 8px 0}
dl{display:grid;grid-template-columns:auto 1fr;gap:6px 16px}dt{opacity:.7}dd{margin:0;overflow-wrap:anywhere}
</style>
</head>
<body>
<p><a href="/">← Torna alla prova</a></p>
<h1>Pagina tecnica</h1>
<button id="probe">Prova i sensori</button><button id="flush">Invia la coda a InfluxDB</button>
<p id="msg" role="status"></p>
<dl id="probeOut"></dl>
<h2>Stato</h2>
<dl id="status"></dl>
<script>
const $=id=>document.getElementById(id);
function table(box,rows){box.replaceChildren();for(const[k,v]of rows){const a=document.createElement('dt'),b=document.createElement('dd');a.textContent=k;b.textContent=v==null||v===''?'—':v;box.append(a,b)}}
async function api(p,m='GET'){const r=await fetch(p,{method:m,cache:'no-store'});return r.json()}
const ok=b=>b?'ok':'NON trovato',deg=v=>v==null?null:v.toFixed(1)+' °C';
async function refresh(){try{const s=await api('/api/status');table($('status'),[
 ['Firmware',s.firmware_version+' ('+s.firmware_build+')'],['Aggiornato',s.firmware_installed_at],['Ora',s.timestamp||'non sincronizzata'],
 ['Sensore altezza',ok(s.distance_sensor_ready)],['Sensore ambiente',ok(s.ambient_sensor_ready)],['Sonda impasto',ok(s.dough_sensor_ready)],
 ['Bus I²C',(s.i2c_bus_valid?'ok':'bloccato')+' · '+s.i2c_addresses],['Memoria',ok(s.storage_ready)],
 ['Wi-Fi',s.wifi_ssid?s.wifi_ssid+' · '+s.rssi_dbm+' dBm':'non connesso'],['IP',s.ip],
 ['InfluxDB',s.influx_configured?s.queue_records+' misure da inviare':'non configurato (facoltativo)'],
 ['Prova',s.session_active?s.session_id+' · '+s.session_measurements+' misure':'nessuna'],['Ultima misura',s.last_measurement_at],
 ['Accesa da',Math.floor(s.uptime_s/60)+' min'],['Ultimo riavvio',s.reset_reason],['Memoria libera',Math.round(s.free_heap_bytes/1024)+' KB'],['Scheda',s.board_profile+' · '+s.device_id]])}
 catch(e){$('msg').textContent='Non raggiungo la scheda.'}setTimeout(refresh,5000)}
$('probe').onclick=async()=>{$('msg').textContent='Misuro…';try{const t=await api('/api/test','POST');$('msg').textContent='';table($('probeOut'),[
 ['Altezza impasto',t.dough_height_mm==null?t.distance_status:t.dough_height_mm.toFixed(1)+' mm'],['Distanza grezza',t.distance_raw_median_mm==null?null:t.distance_raw_median_mm+' mm'],
 ['Impasto',deg(t.dough_temperature_c)],['Ambiente',deg(t.ambient_temperature_c)],['Umidità',t.humidity_pct==null?null:t.humidity_pct.toFixed(0)+' %']])}catch(e){$('msg').textContent='Misura non riuscita.'}};
$('flush').onclick=async()=>{try{$('msg').textContent=(await api('/api/influx/flush','POST')).message}catch(e){$('msg').textContent='Invio non riuscito.'}};
refresh();
</script>
</body></html>
)HTML";
