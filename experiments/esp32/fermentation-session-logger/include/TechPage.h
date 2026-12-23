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
<p><a href="/vasi">Tara, sonde e misure dal vivo</a></p>
<button id="flush">Invia la coda a InfluxDB</button>
<p id="msg" role="status"></p>
<h2>Stato</h2>
<dl id="status"></dl>
<script>
const $=id=>document.getElementById(id);
function table(box,rows){box.replaceChildren();for(const[k,v]of rows){const a=document.createElement('dt'),b=document.createElement('dd');a.textContent=k;b.textContent=v==null||v===''?'—':v;box.append(a,b)}}
async function api(p,m='GET'){const r=await fetch(p,{method:m,cache:'no-store'});return r.json()}
const ok=b=>b?'ok':'NON trovato';
async function refresh(){try{const s=await api('/api/status');table($('status'),[
 ['Firmware',s.firmware_version+' ('+s.firmware_build+')'],['Aggiornato',s.firmware_installed_at],['Ora',s.timestamp||'non sincronizzata'],
 ['Multiplexer',s.mux_present?'ok':'non trovato (un vaso solo)'],['I²C',s.sda_gpio<0?'NON trovato':'SDA GPIO'+s.sda_gpio+' · SCL GPIO'+s.scl_gpio],
 ['Sonde impasto',s.probe_gpio<0?'NON trovate':'GPIO'+s.probe_gpio],['Orologio RTC',s.rtc_present?'ok':'non trovato o senza ora'],['Memoria interna',ok(s.storage_ready)],['MicroSD',ok(s.sd_ready)],
 ['Wi-Fi',s.wifi_ssid?s.wifi_ssid+' · '+s.rssi_dbm+' dBm':'non connesso'],['IP',s.ip],
 ['InfluxDB',s.influx_configured?s.queue_records+' misure da inviare':'non configurato (facoltativo)'],
 ['Prove',s.session_active?'in corso':'nessuna'],['Ultima misura',s.last_measurement_at],
 ['Accesa da',Math.floor(s.uptime_s/60)+' min'],['Ultimo riavvio',s.reset_reason],['Memoria libera',Math.round(s.free_heap_bytes/1024)+' KB'],['Scheda',s.board_profile+' · '+s.device_id]])}
 catch(e){$('msg').textContent='Non raggiungo la scheda.'}setTimeout(refresh,5000)}
$('flush').onclick=async()=>{try{$('msg').textContent=(await api('/api/influx/flush','POST')).message}catch(e){$('msg').textContent='Invio non riuscito.'}};
refresh();
</script>
</body></html>
)HTML";
