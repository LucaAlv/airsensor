import importlib
import os
import sqlite3
import sys
import tempfile
import time
import unittest
from contextlib import closing
from pathlib import Path

READING = {
    "co2_ppm": 742,
    "scd_temperature_c": 22.4,
    "scd_humidity_pct": 41.2,
    "sht_temperature_c": 21.3,
    "sht_humidity_pct": 44.6,
    "pm1_0_ug_m3": 5,
    "pm2_5_ug_m3": 9,
    "pm10_ug_m3": 12,
}


class ReadingsApiTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.database = Path(directory.name) / "readings.sqlite3"

    def start_receiver(self):
        """Start the receiver as a fresh process would, on this test's database."""
        os.environ["AIRSENSOR_DATABASE"] = str(self.database)
        self.addCleanup(os.environ.pop, "AIRSENSOR_DATABASE", None)
        sys.modules.pop("app", None)
        return importlib.import_module("app").app.test_client()

    def history(self, client):
        response = client.get("/api/readings?hours=1")
        self.assertEqual(response.status_code, 200)
        return response.get_json()["readings"]

    def test_returns_saved_sht41_readings(self):
        client = self.start_receiver()

        self.assertEqual(client.post("/api/readings", json=READING).status_code, 201)

        [saved] = self.history(client)
        self.assertEqual(saved["sht_temperature_c"], 21.3)
        self.assertEqual(saved["sht_humidity_pct"], 44.6)

    def test_returns_saved_particle_readings(self):
        client = self.start_receiver()

        self.assertEqual(client.post("/api/readings", json=READING).status_code, 201)

        [saved] = self.history(client)
        self.assertEqual(saved["pm1_0_ug_m3"], 5)
        self.assertEqual(saved["pm2_5_ug_m3"], 9)
        self.assertEqual(saved["pm10_ug_m3"], 12)

    def test_saves_co2_when_the_other_sensors_failed(self):
        client = self.start_receiver()
        missing = {name: None for name in READING if name.startswith(("sht_", "pm"))}

        response = client.post("/api/readings", json={**READING, **missing})
        self.assertEqual(response.status_code, 201)

        [saved] = self.history(client)
        self.assertEqual(saved["co2_ppm"], 742)
        self.assertIsNone(saved["sht_temperature_c"])
        self.assertIsNone(saved["pm2_5_ug_m3"])

    def test_rejects_impossible_values(self):
        client = self.start_receiver()
        for field, value in [
            ("sht_temperature_c", 200),
            ("sht_humidity_pct", 101),
            ("pm1_0_ug_m3", -1),
            ("pm2_5_ug_m3", "9"),
            ("pm10_ug_m3", 65536),
        ]:
            with self.subTest(field=field):
                response = client.post("/api/readings", json={**READING, field: value})
                self.assertEqual(response.status_code, 400)
        self.assertEqual(self.history(client), [])

    def test_upgrades_a_database_from_the_dht11_version(self):
        with closing(sqlite3.connect(self.database)) as database, database:
            database.execute(
                """
                CREATE TABLE readings (
                    received_at REAL NOT NULL,
                    co2_ppm INTEGER NOT NULL,
                    scd_temperature_c REAL NOT NULL,
                    scd_humidity_pct REAL NOT NULL,
                    dht_temperature_c REAL,
                    dht_humidity_pct REAL
                )
                """
            )
            database.execute(
                "INSERT INTO readings VALUES (?, 900, 23.0, 40.0, 24.0, 38.0)",
                (time.time() - 60,),
            )

        client = self.start_receiver()
        self.assertEqual(client.post("/api/readings", json=READING).status_code, 201)

        old, new = self.history(client)
        self.assertEqual(old["co2_ppm"], 900)
        self.assertIsNone(old["sht_temperature_c"])
        self.assertEqual(new["sht_temperature_c"], 21.3)

        # Restarting on an already upgraded database keeps every row.
        self.assertEqual(len(self.history(self.start_receiver())), 2)


if __name__ == "__main__":
    unittest.main()
