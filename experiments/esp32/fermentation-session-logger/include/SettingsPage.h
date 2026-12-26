#pragma once

#include <Arduino.h>

// Device settings page (/settings): firmware and OTA status, Wi-Fi networks,
// InfluxDB endpoints. Passwords and tokens are write-only: the page only
// learns whether they are set.
static const char SETTINGS_HTML[] PROGMEM = R"HTML(
<!doctype html>
<html lang="it">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>Impostazioni · FermentLab</title>
  <style>
    :root{color-scheme:dark;--bg:#101714;--panel:#18231e;--line:#2b3c33;--text:#f3f7f4;--muted:#a9b8af;--green:#52d68a;--red:#ff6b6b;--amber:#ffc857}
    *{box-sizing:border-box}body{margin:0;background:radial-gradient(circle at top,#20372b 0,var(--bg) 48%);color:var(--text);font:16px/1.45 system-ui,sans-serif;min-height:100vh}
    main{width:min(760px,calc(100% - 28px));margin:0 auto;padding:28px 0 96px}header{display:flex;justify-content:space-between;gap:16px;align-items:center;margin-bottom:22px}
    h1{font-size:clamp(28px,7vw,42px);letter-spacing:-.04em;margin:0}h2{margin:0 0 10px;font-size:20px}.eyebrow{color:var(--green);font-size:12px;font-weight:800;letter-spacing:.16em;text-transform:uppercase}
    .panel{background:rgba(24,35,30,.92);border:1px solid var(--line);border-radius:20px;padding:20px;box-shadow:0 18px 50px #0005;margin-bottom:16px}
    .muted{color:var(--muted);font-size:14px}a.nav{color:var(--text);border:1px solid var(--line);border-radius:12px;padding:9px 12px;text-decoration:none;font-weight:700}
    .rows div{display:flex;justify-content:space-between;gap:12px;border-bottom:1px solid var(--line);padding:8px 0}.rows span:first-child{color:var(--muted)}.rows span:last-child{text-align:right;overflow-wrap:anywhere}
    .version{font-size:28px;font-weight:800;letter-spacing:-.02em}.tag{display:inline-block;border:1px solid var(--line);border-radius:999px;padding:2px 9px;font-size:12px;color:var(--amber);margin-left:8px;vertical-align:middle}
    label{display:block;color:var(--muted);font-size:12px;font-weight:700}input[type=text],input[type=password],input[type=url],select{display:block;width:100%;margin-top:5px;border:1px solid var(--line);border-radius:10px;background:#101814;color:var(--text);font:inherit;padding:10px}
    .grid{display:grid;grid-template-columns:1fr 1fr;gap:10px}.net{display:grid;grid-template-columns:28px 1fr 1fr;gap:10px;align-items:end;margin-bottom:10px}.net b{color:var(--muted);padding-bottom:12px}
    .check{display:flex;gap:8px;align-items:center;margin:14px 0 4px;font-size:15px}.check input{width:auto}
    button{appearance:none;border:0;border-radius:14px;padding:13px 18px;font:inherit;font-weight:800;cursor:pointer;background:var(--green);color:#102017}button.light{background:#e8efe9;color:#152019}button:disabled{opacity:.45;cursor:wait}
    .bar{position:fixed;left:0;right:0;bottom:0;background:#0d1411ee;border-top:1px solid var(--line);padding:12px}.bar>div{width:min(760px,100%);margin:auto;display:flex;gap:12px;align-items:center;justify-content:space-between}
    #message{color:var(--amber);font-size:14px}.result{margin-top:12px;color:var(--amber);font-size:14px;min-height:20px}
    @media(max-width:540px){.grid{grid-template-columns:1fr}.net{grid-template-columns:22px 1fr}.net .pw{grid-column:2}}
  </style>
</head>
<body>
<main>
  <header><div><div class="eyebrow">ESP32 · dispositivo</div><h1>Impostazioni</h1></div><a class="nav" href="/">← Pannello</a></header>

  <section class="panel">
    <h2>Firmware</h2>
    <div><span id="fwVersion" class="version">—</span><span id="fwDev" class="tag" hidden>build locale</span></div>
    <div class="rows">
      <div><span>Ultimo aggiornamento</span><span id="fwInstalled">—</span></div>
      <div><span>Compilato</span><span id="fwBuild">—</span></div>
      <div><span>Ultima release su GitHub</span><span id="fwLatest">—</span></div>
      <div><span>Ultimo controllo</span><span id="fwChecked">—</span></div>
    </div>
    <div id="fwResult" class="result"></div>
    <label class="check"><input id="otaAuto" type="checkbox"> Aggiornamento automatico (ogni 6 ore, solo a sessione ferma)</label>
    <div class="muted" id="otaNote"></div>
    <label for="ghToken">Token GitHub (sola lettura, solo per il repo FermentLab)</label>
    <input id="ghToken" type="password" autocomplete="off">
    <label class="check"><input id="ghClear" type="checkbox"> Cancella il token salvato</label>
    <p><button id="checkButton" class="light">Controlla aggiornamenti ora</button></p>
  </section>

  <section class="panel">
    <h2>Wi-Fi</h2>
    <div class="muted" style="margin-bottom:12px">Reti provate in ordine. Password vuota = resta quella salvata. Per togliere una rete svuota il nome.</div>
    <div id="networks"></div>
    <label>Rete di casa (lì si usa InfluxDB sul NAS, altrove quello sul PC)<select id="homeSsid"></select></label>
  </section>

  <section class="panel">
    <h2>InfluxDB · NAS</h2>
    <div class="grid">
      <label>URL<input id="nasUrl" type="url" placeholder="http://192.168.1.10:8086"></label>
      <label>Token<input id="nasToken" type="password" autocomplete="new-password"></label>
      <label>Organization<input id="nasOrg" type="text"></label>
      <label>Bucket<input id="nasBucket" type="text"></label>
    </div>
  </section>

  <section class="panel">
    <h2>InfluxDB · PC</h2>
    <div class="grid">
      <label>URL<input id="pcUrl" type="url" placeholder="http://192.168.1.20:8086"></label>
      <label>Token<input id="pcToken" type="password" autocomplete="new-password"></label>
      <label>Organization<input id="pcOrg" type="text"></label>
      <label>Bucket<input id="pcBucket" type="text"></label>
    </div>
  </section>
</main>
<div class="bar"><div><span id="message"></span><button id="saveButton">Salva impostazioni</button></div></div>
<script>
  const $=id=>document.getElementById(id);let settings=null;
  async function api(path,options={}){const c=new AbortController();const t=setTimeout(()=>c.abort(),options.timeoutMs||6000);try{const r=await fetch(path,{cache:'no-store',...options,signal:c.signal});if(!r.ok)throw new Error('HTTP '+r.status);return await r.json()}finally{clearTimeout(t)}}
  const date=s=>s?s.slice(8,10)+'/'+s.slice(5,7)+'/'+s.slice(0,4)+' '+s.slice(11,16):null;
  function renderFirmware(s){$('fwVersion').textContent=s.firmware_version;$('fwDev').hidden=!s.ota_development_build;$('fwBuild').textContent=s.firmware_build;
    const how=s.firmware_install_method==='ota'?'via OTA':s.firmware_install_method==='usb'?'via USB':'';const prev=s.firmware_previous_version?' · prima '+s.firmware_previous_version:'';
    $('fwInstalled').textContent=(date(s.firmware_installed_at)||'data non ancora nota')+(how?' '+how:'')+prev;
    $('fwLatest').textContent=s.ota_latest_version||'—';$('fwChecked').textContent=date(s.ota_last_check_at)||'mai';
    $('fwResult').textContent=s.ota_check_pending?'Controllo in corso...':(s.firmware_pending_verify?'Nuovo firmware in prova: viene confermato dopo un minuto di funzionamento. ':'')+(s.ota_last_result||'');
    $('otaNote').textContent=s.ota_development_build?'Build locale (0.0.0-dev): l’aggiornamento automatico è sospeso finché non installi una release, anche col pulsante qui sotto.':''}
  function homeOptions(){const sel=$('homeSsid'),current=sel.dataset.value||'';sel.innerHTML='';const first=document.createElement('option');first.value='';first.textContent='Prima rete della lista';sel.appendChild(first);
    document.querySelectorAll('.ssid').forEach(i=>{if(!i.value.trim())return;const o=document.createElement('option');o.value=i.value.trim();o.textContent=i.value.trim();sel.appendChild(o)});sel.value=[...sel.options].some(o=>o.value===current)?current:''}
  function renderSettings(c){settings=c;const box=$('networks');box.innerHTML='';c.wifi.forEach((n,i)=>{const row=document.createElement('div');row.className='net';
      row.innerHTML='<b>'+(i+1)+'</b><label>Nome rete (SSID)<input class="ssid" type="text" maxlength="32"></label><label class="pw">Password<input class="pass" type="password" maxlength="63" autocomplete="new-password"></label>';
      row.querySelector('.ssid').value=n.ssid;row.querySelector('.pass').placeholder=n.password_set?'salvata':(n.ssid?'nessuna (rete aperta)':'');row.querySelector('.ssid').addEventListener('input',homeOptions);box.appendChild(row)});
    $('homeSsid').dataset.value=c.home_ssid;homeOptions();
    for(const p of['nas','pc']){$(p+'Url').value=c[p].url;$(p+'Org').value=c[p].org;$(p+'Bucket').value=c[p].bucket;$(p+'Token').value='';$(p+'Token').placeholder=c[p].token_set?'salvato':'non impostato'}
    $('otaAuto').checked=c.ota_auto;$('ghToken').value='';$('ghClear').checked=false;$('ghToken').placeholder=c.github_token_set?'salvato':'non impostato'}
  function collect(){return{wifi:[...document.querySelectorAll('.net')].map(r=>({ssid:r.querySelector('.ssid').value.trim(),password:r.querySelector('.pass').value})),home_ssid:$('homeSsid').value,
    nas:{url:$('nasUrl').value.trim(),org:$('nasOrg').value.trim(),bucket:$('nasBucket').value.trim(),token:$('nasToken').value},
    pc:{url:$('pcUrl').value.trim(),org:$('pcOrg').value.trim(),bucket:$('pcBucket').value.trim(),token:$('pcToken').value},ota_auto:$('otaAuto').checked,github_token:$('ghToken').value.trim(),clear_github_token:$('ghClear').checked}}
  async function load(){try{renderSettings(await api('/api/settings'))}catch(e){$('message').textContent='Impostazioni non leggibili: '+e.message}}
  async function poll(){try{renderFirmware(await api('/api/status',{timeoutMs:3500}))}catch(e){$('fwResult').textContent='ESP32 non raggiungibile (se si sta aggiornando, riprova tra un minuto).'}setTimeout(poll,3000)}
  $('saveButton').addEventListener('click',async()=>{const b=$('saveButton');b.disabled=true;$('message').textContent='Salvataggio...';try{const r=await api('/api/settings',{method:'PUT',headers:{'Content-Type':'application/json'},body:JSON.stringify(collect())});$('message').textContent=r.message;if(r.ok)await load()}catch(e){$('message').textContent='Salvataggio fallito: '+e.message}finally{b.disabled=false}});
  $('checkButton').addEventListener('click',async()=>{const b=$('checkButton');b.disabled=true;try{const r=await api('/api/ota/check',{method:'POST'});$('fwResult').textContent=r.message}catch(e){$('fwResult').textContent='Richiesta fallita: '+e.message}finally{setTimeout(()=>b.disabled=false,4000)}});
  load();poll();
</script>
</body>
</html>
)HTML";
