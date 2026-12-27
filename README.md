# airsensor

The ESP32 reads CO₂, temperature, humidity, and particulate matter. It can send readings over Wi-Fi to a
Raspberry Pi on your home network. The Pi timestamps and saves each received sample
in SQLite and serves a dashboard with 1-, 6-, and 24-hour views.

## Wiring

| Part | Measures | Power | Connection |
|---|---|---|---|
| SCD40 (`0x62`) | CO₂, temperature, humidity | 3.3 V | SDA → GPIO 21, SCL → GPIO 22 |
| SHT41 (`0x44`) | Temperature, humidity | 3.3 V | SDA → GPIO 21, SCL → GPIO 22 |
| OLED (`0x3C`) | – | 3.3 V | SDA → GPIO 21, SCL → GPIO 22 |
| PMS5003 | PM1.0, PM2.5, PM10 | 5 V | Sensor TX → GPIO 16, sensor RX → GPIO 17 |

Connect all grounds together. The PMS5003 needs 5 V for its fan, but its data lines
are 3.3 V. GPIO 16 and 17 are unavailable on ESP32-WROVER boards, so change
`PMS_RX_PIN` and `PMS_TX_PIN` in `src/main.cpp` there.

Particle readings start about 30 seconds after power-up, once the airflow is stable.
If the SHT41 or PMS5003 fails, the monitor keeps running and records its values as
missing.

## Start the receiver on the Pi

Copy this project to your Raspberry Pi. On Raspberry Pi OS, open a terminal in the
project directory and run:

```sh
cd receiver
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
hostname -I
```

If creating the virtual environment reports that `venv` is missing, install
`python3-venv` with `sudo apt install python3-venv` and retry. Use your Pi's LAN IPv4
address in the next command:

```sh
.venv/bin/waitress-serve --listen=192.168.0.214:8080 app:app
```

Leave the receiver running while collecting data. From any browser on the same
network, open `http://192.168.0.214:8080/` using your Pi's address. The dashboard starts
empty and refreshes every 30 seconds. The receiver creates `receiver/readings.sqlite3`
and keeps its historical rows across restarts. A DHCP reservation on your router can
keep the Pi's address stable.

## Configure and flash the ESP32

On the computer you use to flash the ESP32, create the local configuration from the
project root:

```sh
cp include/telemetry_config.example.h include/telemetry_config.h
```

Fill in your Wi-Fi name and password and set `TELEMETRY_URL` to your Pi's address,
including `:8080/api/readings`. The real configuration file is ignored by Git.
Run **PlatformIO → Upload** or use `pio run -e esp32dev -t upload`.

The firmware attempts an upload about every 30 seconds. The serial monitor reports
`Telemetry: saved (201)` when the Pi records a sample. If the Pi or Wi-Fi is down,
the OLED keeps showing live readings and the ESP32 resumes uploads when the
connection returns. Measurements taken during the outage are skipped.

## Update an existing installation

Update and restart the receiver on the Pi before flashing the ESP32. The receiver adds
the new columns to `readings.sqlite3` when it starts and keeps the existing rows. Older
DHT11 values stay in the file but no longer appear on the dashboard.

## Run the tests

The tests need no hardware. On the development computer, run the firmware tests from
the project root:

```sh
pio test -e native
```

Run the receiver tests from `receiver`, using its virtual environment:

```sh
.venv/bin/python -m unittest
```
