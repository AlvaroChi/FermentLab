# Firmware FermentLab

Come si usa è spiegato nel [README principale](../../../README.md). Qui c'è
quello che serve per montarlo, aggiornarlo e metterci le mani.

## Collegamenti

Tre vasi con ESP32-S3-Zero:

| Cosa | Dove |
|---|---|
| Multiplexer TCA9548A | I2C della scheda |
| Vaso 1, 2, 3: VL53L4CD + SHT31 | canale 0, 1, 2 del multiplexer |
| Sonde DS18B20, tutte sullo stesso filo | GPIO10 (GPIO4 col cablaggio KiCad), 4,7 kOhm verso 3V3 |
| microSD | SCK 4, MISO 5, MOSI 6, CS 7 |
| DS3231, facoltativo | I2C della scheda, prima del multiplexer |
| Alimentazione sensori | 3V3 e GND |

L'I2C può stare su SDA 8 / SCL 9 (prove al banco) o SDA 1 / SCL 2 (KiCad): la
scheda prova entrambi e usa quello dove rispondono i sensori. Cerca da sola anche
il filo delle sonde. Quello che ha trovato è scritto nella pagina tecnica.

| Card, formato FAT32 | Contenuto |
|---|---|
| `/misure` | un CSV per prova e vaso |
| `/prove` | risultati e curve per la pagina |
| `/influx-queue` | misure non ancora mandate al NAS |

La scheda resta sempre accesa: niente deep sleep.

Senza multiplexer funziona il primo prototipo a un vaso, anche con VL53L0X e
ESP32 classico (SDA 21, SCL 22, sonda 27); il menu dei vasi sparisce.

LED: azzurro a impulsi = pronta, arancione lento = prova in corso, rosso veloce
= sensore di altezza o memoria non funzionano, verde = sta provando i sensori.
Wi-Fi o NAS assenti non fanno scattare il rosso: in frigo è normale.

## Wi-Fi e InfluxDB

Si impostano da `http://fermentlab.local/settings` e restano nella scheda anche
dopo gli aggiornamenti. Se non c'è una rete raggiungibile per un minuto la scheda
apre la rete `FermentLab-Setup-XXXX` (password `fermentlab`): collegati e apri
`http://192.168.4.1/settings`.

InfluxDB è facoltativo. Se è configurato, le misure aspettano in coda sulla
microSD finché il server non risponde, anche per settimane. Senza card la coda sta
nella memoria interna: circa un giorno con tre vasi, quasi tre con uno.

`include/secrets.h` è un'alternativa per le build locali: vedi
`include/secrets.example.h`. È escluso da Git.

## Aggiornamenti OTA

Il logger si aggiorna da solo dalle GitHub Release di questo repository
(repo privato: serve un token GitHub, vedi sotto):

- controlla 2 minuti dopo l'avvio e poi ogni 6 ore, **solo a sessione ferma**
  e con Wi-Fi e orologio validi;
- prende la release `logger-vX.Y.Z` piu' recente con il file per la sua scheda
  (`fermentlab-logger-esp32dev.bin` o `fermentlab-logger-esp32s3zero.bin`),
  verifica dimensione e SHA-256, la scrive nello slot OTA libero e si riavvia;
- il nuovo firmware resta "in prova": viene confermato dopo un minuto con
  l'interfaccia web attiva. Se va in crash o non diventa raggiungibile entro
  10 minuti, il bootloader torna alla versione precedente.

La pagina principale mostra sempre versione e data dell'ultimo aggiornamento
(via OTA o via USB). In `/settings` ci sono build, ultima release vista, esito
dell'ultimo controllo, il pulsante **Controlla aggiornamenti ora** e
l'interruttore dell'aggiornamento automatico.

Le build locali hanno versione `0.0.0-dev`: l'aggiornamento automatico e'
sospeso, cosi' una build di sviluppo caricata via USB non viene sostituita.
Il pulsante manuale funziona comunque.

### Token GitHub

Con il repository privato serve un token di sola lettura. Su GitHub: **Settings →
Developer settings → Fine-grained tokens**, solo il repository `FermentLab`,
permesso **Contents: Read-only**. Poi va incollato in `/settings`, nel riquadro
del firmware. Resta nella memoria della scheda e viene mandato solo a
`api.github.com`. Quando scade, la pagina lo dice e basta metterne uno nuovo.

La prima versione con il token va caricata via USB sulle schede che hanno un
firmware precedente: quelle non sanno leggere un repository privato.

### Primo passaggio via USB

Se sulla scheda c'è ancora un firmware senza OTA, il primo caricamento va fatto
via USB. Cancella la memoria delle misure: prima svuota la coda verso InfluxDB.

### Pubblicare una release

Dal sito di GitHub: **Actions → Logger firmware → Run workflow**, scrivere la
versione (es. `1.2.0`) e avviare. In alternativa da terminale:

```powershell
git tag logger-v1.2.0
git push origin logger-v1.2.0
```

La Action compila entrambe le schede, controlla che il firmware stia nello slot
OTA da 1,56 MB e pubblica la release. Ogni push che tocca il logger viene
comunque compilato, senza pubblicare.

## Compilare

```powershell
pio run -e esp32s3zero --target upload
pio run -e esp32dev --target upload
```

Se lo S3-Zero non entra in download: tieni premuto BOOT, premi e rilascia RESET,
rilascia BOOT.

## Dove mettere le mani

| File | Cosa fa |
|---|---|
| `src/DoughTracker.cpp` | Crescita, frigo, raddoppio, frasi. **Tutte le soglie sono in cima** |
| `include/HomePage.h` | La pagina del telefono |
| `src/GlassSensors.cpp` | Tutti i sensori, vaso per vaso; tara e sonde |
| `src/SdArchive.cpp`, `src/CsvLog.cpp` | microSD e formato dei CSV |
| `src/TestStore.cpp` | Ricetta e prova in corso di ogni vaso, archivio |
| `src/main.cpp` | Avvio e fine delle prove, Wi-Fi, ciclo di misura |
| `include/Config.h` | Pin, calibrazione del sensore, intervallo |

`test/run.sh` prova la logica sul PC con impasti finti, senza scheda. La stessa
prova gira su GitHub a ogni push, prima della compilazione.

## Da non toccare senza riprovare sulla scheda

Sono comportamenti nati da crash reali dello S3-Zero (agosto 2026):

- lo START non scrive su flash: la prima scrittura arriva con la prima misura;
- all'avvio un segmento di coda incompleto non si cancella né si ripara, si
  salta e si continua su uno nuovo;
- un segmento si cancella solo dopo una risposta 2xx di InfluxDB.

Dopo una modifica: riavvio, START, cinque misure, stacca la corrente a prova in
corso, riattacca e controlla che continui, togli e rimetti la microSD, STOP.
