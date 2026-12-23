#!/usr/bin/env python3
"""Manda a InfluxDB (sul NAS) i file CSV della microSD del FermentLab.

    python tools/sd_to_influx.py E:\\            la card nel PC
    python tools/sd_to_influx.py fermentlab.zip  lo zip scaricato dalla pagina

URL, organizzazione, bucket e token si prendono dalle variabili
FERMENTLAB_INFLUX_URL, _ORG, _BUCKET e _TOKEN oppure dalle opzioni. Si puo'
rilanciare quanto si vuole: le stesse misure non vengono duplicate, nemmeno se
la scheda le aveva gia' mandate da sola. Serve solo Python, nessuna libreria.
"""

import argparse
import csv
import io
import math
import os
import sys
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path

FIELDS = {  # colonna CSV -> campo InfluxDB
    "altezza_mm": "dough_height_mm",
    "impasto_c": "temperature_dough_c",
    "ambiente_c": "temperature_ambient_c",
    "umidita_pct": "humidity_pct",
    "distanza_mm": "distance_mm",
}
BATCH = 2000


def read_files(source: Path):
    if source.is_file() and source.suffix.lower() == ".zip":
        with zipfile.ZipFile(source) as archive:
            for name in sorted(archive.namelist()):
                if name.lower().endswith(".csv"):
                    yield name, archive.read(name)
    elif source.is_file():
        yield source.name, source.read_bytes()
    else:
        folder = source / "misure" if (source / "misure").is_dir() else source
        for path in sorted(folder.glob("*.csv")):
            yield path.name, path.read_bytes()


def tag(value: str) -> str:
    for char in "\\ ,=":
        value = value.replace(char, "\\" + char)
    return value


def text(value: str) -> str:
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def number(value: str):
    """La virgola decimale torna punto; None se la cella e' vuota o rotta."""
    try:
        result = float(value.replace(",", "."))
    except ValueError:
        return None
    return result if math.isfinite(result) else None


def to_lines(content: bytes):
    """Righe line protocol, con gli stessi tag e tempi che usa la scheda."""
    rows = csv.reader(
        io.StringIO(content.decode("utf-8-sig", errors="replace")), delimiter=";"
    )
    info, columns, lines, tags = {}, None, [], ""
    for row in rows:
        if not row:
            continue
        if columns is None:
            if row[0] != "ora":
                if len(row) > 1:
                    info[row[0]] = row[1].strip()
                continue
            columns = row
            start = int(info["inizio_epoch"])
            tags = (
                f"device_id={tag(info['scheda'])},session_id={tag(info['sessione'])},"
                f"vessel_id=vessel-{int(info['vaso'])}"
            )
            fields = ['schema="fermentlab.session.v1"']
            name = info.get("nome") or info.get("farina")
            for key, value in (
                ("name", name),
                ("flours_summary", info.get("farina")),
                ("yeast_type", info.get("lievito")),
                ("notes", info.get("note")),
            ):
                if value:
                    fields.append(f"{key}={text(value)}")
            for key, column in (
                ("hydration_pct", "acqua_pct"),
                ("yeast_pct", "lievito_pct"),
                ("autolyse_min", "autolisi_min"),
            ):
                value = number(info.get(column, ""))
                if value is not None:
                    fields.append(f"{key}={value:.3f}")
            lines.append(f"session_start,{tags} {','.join(fields)} {start}")
            continue
        # Una riga tagliata da un blackout, o il risultato in fondo, si salta.
        if len(row) != len(columns) or not row[-1].isdigit() or len(row[-1]) != 10:
            continue
        cells = dict(zip(columns, row))
        epoch = int(cells["epoch"])
        fields = [
            f"sequence={int(cells['numero'])}i",
            f"elapsed_ms={max(0, epoch - start) * 1000}i",
        ]
        for column, field in FIELDS.items():
            value = number(cells[column])
            if value is not None:
                fields.append(f"{field}={value:.3f}")
        lines.append(f"fermentation_measurement,{tags} {','.join(fields)} {epoch}")
    if columns is None:
        raise ValueError("non e' un file del FermentLab")
    return lines


def send(args, lines):
    query = urllib.parse.urlencode(
        {"org": args.org, "bucket": args.bucket, "precision": "s"}
    )
    for i in range(0, len(lines), BATCH):
        request = urllib.request.Request(
            f"{args.url.rstrip('/')}/api/v2/write?{query}",
            data="\n".join(lines[i : i + BATCH]).encode(),
            headers={"Authorization": f"Token {args.token}"},
            method="POST",
        )
        urllib.request.urlopen(request, timeout=30).close()


def main() -> int:
    env = lambda key, default="": os.environ.get("FERMENTLAB_INFLUX_" + key, default)
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("source", type=Path, help="card, cartella, .csv o .zip")
    parser.add_argument("--url", default=env("URL"))
    parser.add_argument("--org", default=env("ORG", "FermentLab"))
    parser.add_argument("--bucket", default=env("BUCKET", "fermentlab"))
    parser.add_argument("--token", default=env("TOKEN"))
    parser.add_argument("--prova", action="store_true", help="legge e conta, non manda")
    args = parser.parse_args()
    if not args.source.exists():
        parser.error(f"non trovo {args.source}")
    if not args.prova and not (args.url and args.token):
        parser.error("servono --url e --token (o le variabili FERMENTLAB_INFLUX_...)")

    done = failed = 0
    for name, content in read_files(args.source):
        try:
            lines = to_lines(content)
            if not args.prova:
                send(args, lines)
        except (ValueError, KeyError) as error:
            print(f"{name}: saltato, {error}")
            failed += 1
            continue
        except urllib.error.HTTPError as error:
            print(f"{name}: InfluxDB dice {error.code}: {error.read().decode()[:200]}")
            return 1
        except OSError as error:
            print(f"{name}: non raggiungo InfluxDB ({error})")
            return 1
        print(f"{name}: {len(lines) - 1} misure")
        done += 1
    print(f"{done} file {'letti' if args.prova else 'mandati'}, {failed} saltati.")
    return 0 if done and not failed else 1


if __name__ == "__main__":
    sys.exit(main())
