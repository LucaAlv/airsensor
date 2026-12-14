import os
import sqlite3
import time
from contextlib import closing
from pathlib import Path

from flask import Flask, jsonify, render_template, request


app = Flask(__name__)
app.config["MAX_CONTENT_LENGTH"] = 1024
database_path = os.environ.get(
    "AIRSENSOR_DATABASE", Path(__file__).with_name("readings.sqlite3")
)

with closing(sqlite3.connect(database_path)) as database:
    database.executescript(
        """
        CREATE TABLE IF NOT EXISTS readings (
            received_at REAL NOT NULL,
            co2_ppm INTEGER NOT NULL,
            scd_temperature_c REAL NOT NULL,
            scd_humidity_pct REAL NOT NULL,
            dht_temperature_c REAL,
            dht_humidity_pct REAL
        );
        CREATE INDEX IF NOT EXISTS readings_received_at ON readings (received_at);
        """
    )


@app.get("/")
def dashboard():
    return render_template("dashboard.html")


def valid_number(value, minimum, maximum):
    return type(value) in (int, float) and minimum <= value <= maximum


@app.post("/api/readings")
def save_reading():
    reading = request.get_json(silent=True)
    if not isinstance(reading, dict):
        return {"error": "Expected a JSON reading"}, 400

    co2 = reading.get("co2_ppm")
    scd_temperature = reading.get("scd_temperature_c")
    scd_humidity = reading.get("scd_humidity_pct")
    dht_temperature = reading.get("dht_temperature_c")
    dht_humidity = reading.get("dht_humidity_pct")

    if type(co2) is not int or not 1 <= co2 <= 65535:
        return {"error": "Invalid CO₂ reading"}, 400
    if not valid_number(scd_temperature, -100, 150) or not valid_number(scd_humidity, 0, 100):
        return {"error": "Invalid SCD40 temperature or humidity"}, 400
    if dht_temperature is not None and not valid_number(dht_temperature, -100, 150):
        return {"error": "Invalid DHT temperature"}, 400
    if dht_humidity is not None and not valid_number(dht_humidity, 0, 100):
        return {"error": "Invalid DHT humidity"}, 400

    with closing(sqlite3.connect(database_path)) as database, database:
        database.execute(
            """
            INSERT INTO readings (
                received_at, co2_ppm, scd_temperature_c, scd_humidity_pct,
                dht_temperature_c, dht_humidity_pct
            ) VALUES (?, ?, ?, ?, ?, ?)
            """,
            (time.time(), co2, scd_temperature, scd_humidity, dht_temperature, dht_humidity),
        )
    return {"saved": True}, 201


@app.get("/api/readings")
def reading_history():
    hours = request.args.get("hours", "24")
    if hours not in {"1", "6", "24"}:
        return {"error": "Choose 1, 6, or 24 hours"}, 400

    end = time.time()
    start = end - int(hours) * 3600
    with closing(sqlite3.connect(database_path)) as database:
        database.row_factory = sqlite3.Row
        readings = database.execute(
            """
            SELECT received_at, co2_ppm, scd_temperature_c, scd_humidity_pct,
                   dht_temperature_c, dht_humidity_pct
            FROM readings
            WHERE received_at BETWEEN ? AND ?
            ORDER BY received_at
            """,
            (start, end),
        ).fetchall()

    response = jsonify(start=start, end=end, readings=[dict(row) for row in readings])
    response.cache_control.no_store = True
    return response
