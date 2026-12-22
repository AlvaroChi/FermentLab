# FermentLab

Un vaso, un sensore di altezza, due termometri. Dice **quanto cresce un impasto
da pizza** e in quanto tempo raddoppia, così si confrontano caldo e freddo,
tanto e poco lievito, autolisi, farine.

Non è uno strumento scientifico: la massa è piccola e il sensore sbaglia di
circa un millimetro. Serve a vedere le differenze tra un impasto e l'altro.

## Come si usa

1. Apri `http://fermentlab.local` dal telefono.
2. Scrivi farina, acqua, lievito, autolisi. Trovi già i valori dell'ultima volta.
3. Metti l'impasto nel vaso, sensore sopra, **Inizia**.
4. Frigo, fuori, di nuovo frigo: fai quello che vuoi, se ne accorge da solo.
5. **Fine prova**. Il risultato resta in "Prove fatte": toccane una o più per
   confrontare le curve.

Il numero grande è la crescita rispetto alla partenza: **+100% = raddoppiato**.
Alla fine resta un dato solo, per esempio *Raddoppiato 3 h 10 dopo il frigo*
oppure *Massimo +60%*.

## Cosa conviene sapere

- **Frigo:** sotto 10° è frigo, sopra 14° è fuori, se dura almeno 10 minuti.
  Aprire la porta non conta. La scheda ci mette un po' ad accorgersene, ma
  segna l'ora in cui il cambio è iniziato.
- **Partenza:** è il punto più basso delle prime due ore, perché appena messo
  nel vaso l'impasto si allarga e cala.
- **Corrente via o Wi-Fi assente:** la prova è salvata sulla scheda a ogni
  misura, una ogni due minuti. Quando torna la corrente riparte da dov'era,
  appena la scheda sa di nuovo che ore sono (serve il Wi-Fi).
- **NAS e InfluxDB sono facoltativi.** Se configurati ricevono tutte le misure.
- La scheda tiene le ultime 30 prove.

## Cosa c'è nel repository

| Cartella | Cosa |
|---|---|
| [`experiments/esp32/fermentation-session-logger`](experiments/esp32/fermentation-session-logger/) | **Il firmware in uso**: montaggio, aggiornamenti, sviluppo |
| `analysis/fermentlab_analyzer` | Analisi avanzata su PC dei dati in InfluxDB. Per l'uso normale non serve |
| `experiments/esp32/vl53l0x-characterization`, `fermentation-height-monitor` | Prove iniziali del sensore, concluse |
| `hardware/kicad` | Schema elettrico |
| `tools` | Registrazione via cavo USB |

Nel repository non vanno mai password Wi-Fi o token.
