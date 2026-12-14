# airsensor

The ESP32 reads CO₂, temperature, and humidity. It can send readings over Wi-Fi to a
Raspberry Pi on your home network. The Pi timestamps and saves each received sample
in SQLite and serves a dashboard with 1-, 6-, and 24-hour views.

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
