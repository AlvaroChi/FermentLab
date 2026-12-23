# FermentLab

Tre vasi, ognuno con un sensore di altezza e due termometri. Dice **quanto cresce un impasto
da pizza** e in quanto tempo raddoppia, così si confrontano caldo e freddo,
tanto e poco lievito, autolisi, farine.

Non è uno strumento scientifico: la massa è piccola e il sensore sbaglia di
circa un millimetro. Serve a vedere le differenze tra un impasto e l'altro.

## Come si usa

La prima volta: **Tara e sonde**, in fondo alla pagina. Si tarano i vasi e si dice
quale sonda sta in quale vaso.

1. Apri `http://fermentlab.local` dal telefono. In alto c'è il menu:
   **1, 2, 3, Tutti**.
2. Tocca un vaso e scrivi farina, acqua, lievito, autolisi. Puoi copiare da un
   altro vaso e cambiare una cosa sola. Passando da un vaso all'altro la ricetta
   resta.
3. **Inizia**: solo quel vaso, oppure insieme agli altri che scegli. Va bene
   qualsiasi combinazione, anche in momenti diversi.
4. Frigo, fuori, di nuovo frigo: ogni vaso se ne accorge da solo.
5. **Fine prova** chiude solo quel vaso. Il risultato resta in "Prove fatte":
   toccane una o più per confrontare le curve.

**Tutti** mostra i tre numeri e le tre curve sovrapposte.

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
  appena la scheda sa di nuovo che ore sono: dal Wi-Fi, o dall'orologio DS3231
  se ha la batteria.
- **Un sensore che si stacca** ferma solo il suo vaso, e viene ritrovato da solo.
- **NAS e InfluxDB sono facoltativi.** Se configurati ricevono tutte le misure.
- La scheda tiene le ultime 45 prove.

## Cosa c'è nel repository

| Cartella | Cosa |
|---|---|
| [`experiments/esp32/fermentation-session-logger`](experiments/esp32/fermentation-session-logger/) | **Il firmware in uso**: montaggio, aggiornamenti, sviluppo |
| `analysis/fermentlab_analyzer` | Analisi avanzata su PC dei dati in InfluxDB. Per l'uso normale non serve |
| `experiments/esp32/vl53l0x-characterization`, `fermentation-height-monitor` | Prove iniziali del sensore, concluse |
| `hardware/kicad` | Schema elettrico |
| `tools` | Registrazione via cavo USB |

Nel repository non vanno mai password Wi-Fi o token.
