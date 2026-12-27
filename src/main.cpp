// This air monitor reads CO2, temperature, humidity, and particulate matter, then
// shows the latest sample on the OLED and in the Serial Monitor. When Wi-Fi is configured, it
// also sends a sample to the Raspberry Pi about every 30 seconds.

// Arduino provides the board APIs, including Serial, delay(), and millis().
// Wire drives the shared I2C bus. Adafruit GFX draws text and shapes, while
// Adafruit SSD1306 transfers that drawing to the physical display.
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// Each sensor has its own driver. WiFi joins the home network, and HTTPClient
// sends measurements to the Pi's HTTP endpoint over that connection.
#include <SensirionI2cScd4x.h>
#include <SensirionI2cSht4x.h>
#include <WiFi.h>
#include <HTTPClient.h>

// These two headers have no Arduino dependencies, so test/ can check them on
// the development computer.
#include "pms5003.h"
#include "telemetry_payload.h"

// telemetry_config.h is a local copy of telemetry_config.example.h and is
// ignored by Git because it contains Wi-Fi credentials. If the file is absent,
// the empty settings keep telemetry disabled and the monitor can run standalone.
#if __has_include("telemetry_config.h")
#include "telemetry_config.h"
#else
constexpr char WIFI_SSID[] = "";
constexpr char WIFI_PASSWORD[] = "";
constexpr char TELEMETRY_URL[] = "";
#endif

// =============================
// Hardware configuration
// =============================

// The OLED, SCD40, and SHT41 share the ESP32's two I2C wires. SDA carries data and
// SCL carries the clock that synchronizes each transfer.
#define SDA_PIN 21
#define SCL_PIN 22

// Screen dimensions are in pixels. The reset value of -1 tells the display
// driver to skip toggling a dedicated OLED reset GPIO.
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_ADDRESS 0x3C
#define OLED_RESET -1

// Each I2C device has its own address (the OLED uses 0x3C), so the ESP32 can
// select any of them over the same pair of wires.
#define SCD40_ADDRESS 0x62
#define SHT41_ADDRESS 0x44

// The PMS5003 sends its readings over a serial port. PMS_RX_PIN receives from
// the sensor's TX wire. PMS_TX_PIN goes to its RX wire, which is unused for now.
// The sensor needs 5 V power for its fan, but its data lines are 3.3 V.
#define PMS_RX_PIN 16
#define PMS_TX_PIN 17

// The PMS5003 needs about 30 seconds of airflow before its values are stable.
// After that it reports at least every few seconds, so a longer silence means
// it is disconnected or failing.
constexpr unsigned long PMS_WARM_UP_MS = 30000;
constexpr unsigned long PMS_TIMEOUT_MS = 10000;

// =============================
// Device instances
// =============================

// The display driver uses the same Wire object as the I2C sensors. The final two
// arguments set I2C to 100 kHz both during OLED transfers and afterward.
Adafruit_SSD1306 display(
    SCREEN_WIDTH,
    SCREEN_HEIGHT,
    &Wire,
    OLED_RESET,
    100000,
    100000
);

// These driver objects are configured in setup() and reused for every sample.
SensirionI2cScd4x scd40;
SensirionI2cSht4x sht41;
Pms5003Decoder pmsDecoder;

// =============================
// Measurement variables
// =============================

// The latest readings for the display, serial output, and upload functions.
// CO2 is in parts per million, temperature in degrees Celsius, humidity in
// percent, and particles in micrograms per cubic metre.
Sample sample;

// The most recent PMS5003 frame and when it arrived. readParticles() decides
// whether it is recent enough to become part of the sample.
ParticleReading latestParticles = {};
unsigned long latestParticlesAt = 0;
bool particlesReceived = false;

// =============================
// CO2 classification
// =============================

// The label comes from CO2 alone. The tests run in ascending order, so the
// ranges are below 800 ppm, 800–999 ppm, 1000–1499 ppm, and 1500 ppm or above.
// These are the monitor's display thresholds for ventilation.
const char* getAirQuality(uint16_t ppm) {
    if (ppm < 800)  return "GOOD";
    if (ppm < 1000) return "FAIR";
    if (ppm < 1500) return "POOR";
    return "VENT!";
}

// =============================
// OLED message
// =============================

// Use a plain text screen while starting up or after a sensor error. The
// drawing functions update a buffer in memory. Calling display.display()
// sends that buffer over I2C so the message appears on the OLED.
void showMessage(const char* message) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.println(message);
    display.display();
}

// =============================
// Draw OLED interface
// =============================

// Rebuild the screen from the latest sample. OLED coordinates begin at the
// top left, with x increasing to the right and y increasing downward.
void updateDisplay() {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    // Put the title on the left. Draw the CO2 label on the same row, aligned
    // with the right edge, and separate this header from the readings.
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.print("AIR MONITOR");

    const char* quality = getAirQuality(sample.co2);

    // At text size 1, each character in the default font occupies 6 pixels
    // including spacing. Subtract the label's width from the screen width.
    display.setCursor(
        128 - strlen(quality) * 6, 0
    );
    display.print(quality);

    display.drawFastHLine(
        0, 9, 128, SSD1306_WHITE
    );

    // Draw the main CO2 number at triple text size. Switch back to size 1 for
    // the unit so it fits alongside the number.
    display.setTextSize(3);
    display.setCursor(0, 12);
    display.print(sample.co2);

    display.setTextSize(1);
    display.setCursor(104, 26);
    display.print("ppm");

    // Translate 400–2000 ppm into a bar width of 0–124 pixels. The extra space
    // inside the 128-pixel outline provides a margin on either side. Clamp
    // values outside the displayed range so the fill stays within the frame.
    int barWidth = map(sample.co2, 400, 2000, 0, 124);
    barWidth = constrain(barWidth, 0, 124);

    display.drawRect(
        0, 38, 128, 7, SSD1306_WHITE
    );

    display.fillRect(
        2, 40, barWidth, 3, SSD1306_WHITE
    );

    // Place the SHT41 temperature and humidity below the bar. It is more
    // accurate than the SCD40, whose own values still go to serial and the Pi.
    // The format prints one decimal place and uses %% for a literal percent sign.
    display.setCursor(0, 47);
    if (isnan(sample.shtTemperature) || isnan(sample.shtHumidity)) {
        display.print("SHT41: Read error");
    } else {
        display.printf(
            "%.1fC  %.1f%% RH",
            sample.shtTemperature,
            sample.shtHumidity
        );
    }

    // Put fine particles on the bottom row. Dashes cover both the warm-up
    // period and a sensor that has stopped reporting.
    display.setCursor(0, 56);
    if (sample.hasParticles) {
        display.printf("PM2.5: %u ug/m3", sample.particles.pm2_5);
    } else {
        display.print("PM2.5: --");
    }

    // Send the completed frame to the OLED in one update.
    display.display();
}

// =============================
// Serial monitor output
// =============================

// Print the same sample over USB serial for diagnostics. Here the readings
// have two decimal places. RH means relative humidity, and the ventilation
// label uses the same CO2 thresholds as the OLED.
void printMeasurements() {
    Serial.println("-------------------------");

    Serial.printf("CO2: %u ppm\n", sample.co2);

    Serial.printf(
        "SCD40: %.2f C | %.2f %% RH\n",
        sample.scdTemperature,
        sample.scdHumidity
    );

    Serial.printf(
        "SHT41: %.2f C | %.2f %% RH\n",
        sample.shtTemperature,
        sample.shtHumidity
    );

    if (sample.hasParticles) {
        Serial.printf(
            "PMS5003: PM1.0 %u | PM2.5 %u | PM10 %u ug/m3\n",
            sample.particles.pm1_0,
            sample.particles.pm2_5,
            sample.particles.pm10
        );
    } else {
        Serial.println("PMS5003: warming up or not responding");
    }

    Serial.printf(
        "Ventilation: %s\n",
        getAirQuality(sample.co2)
    );
}

// =============================
// Raspberry Pi telemetry
// =============================

// Wi-Fi events distinguish joining the access point from obtaining an IP.
// The disconnect reason comes from the driver. Remember the last reason on
// the event task so repeated retries with the same failure log only once.
void logWiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
    static int lastDisconnectReason = -1;

    switch (event) {
        case ARDUINO_EVENT_WIFI_STA_CONNECTED:
            lastDisconnectReason = -1;
            Serial.println("Telemetry: joined Wi-Fi access point, waiting for IP");
            break;
        case ARDUINO_EVENT_WIFI_STA_DISCONNECTED: {
            int reason = info.wifi_sta_disconnected.reason;
            if (reason != lastDisconnectReason) {
                lastDisconnectReason = reason;
                Serial.printf("Telemetry: Wi-Fi disconnected (reason %d)\n", reason);
            }
            break;
        }
        default:
            break;
    }
}

void uploadMeasurements() {
    // An empty Wi-Fi name or receiver URL disables uploads.
    if (!WIFI_SSID[0] || !TELEMETRY_URL[0]) return;

    // The static variable remembers the previous Wi-Fi status across calls.
    // Print on changes so an outage does not repeat the same log every sample.
    static wl_status_t lastWiFiStatus = WL_NO_SHIELD;
    wl_status_t wifiStatus = WiFi.status();
    if (wifiStatus != lastWiFiStatus) {
        lastWiFiStatus = wifiStatus;
        if (wifiStatus == WL_CONNECTED) {
            Serial.printf("Telemetry: Wi-Fi connected (%s)\n", WiFi.localIP().toString().c_str());
        } else {
            Serial.printf("Telemetry: waiting for Wi-Fi (status %d)\n", static_cast<int>(wifiStatus));
        }
    }

    // Let the Wi-Fi driver finish connecting or handle automatic reconnects.
    // Check the connection before updating the upload timer. A sample can
    // go out as soon as Wi-Fi is ready and the upload interval has elapsed.
    if (wifiStatus != WL_CONNECTED) return;

    // Take the first upload opportunity immediately and then wait at least
    // 30 seconds between attempts. Subtracting unsigned timestamps keeps
    // this elapsed-time check working when millis() wraps around.
    constexpr unsigned long uploadInterval = 30000;
    static unsigned long lastAttempt = millis() - uploadInterval;
    unsigned long now = millis();
    if (now - lastAttempt < uploadInterval) return;
    lastAttempt = now;

    // Send the latest sample as a single JSON object. The field names match
    // the receiver's API and include the unit of each measurement. The Pi
    // adds the timestamp when it saves the reading.
    char payload[256];
    if (!formatPayload(sample, payload, sizeof(payload))) {
        Serial.println("Telemetry: reading does not fit in the upload buffer");
        return;
    }

    // WiFiClient provides the network connection and HTTPClient uses it to
    // send a POST to the URL from telemetry_config.h.
    WiFiClient connection;
    HTTPClient http;
    if (!http.begin(connection, TELEMETRY_URL)) {
        Serial.println("Telemetry URL is invalid");
        return;
    }

    // Limit connection and response waits so an unreachable Pi only briefly
    // delays the sensor loop. Each timeout is set to 1,000 milliseconds.
    http.setConnectTimeout(1000);
    http.setTimeout(1000);
    http.addHeader("Content-Type", "application/json");
    int status = http.POST(payload);
    http.end();
    // The receiver sends HTTP 201 once it has saved the sample. A failed
    // upload leaves a gap in the history. The next attempt sends a fresh sample.
    Serial.printf("Telemetry: %s (%d)\n", status == 201 ? "saved" : "upload failed", status);
}

// =============================
// Particle sensor
// =============================

// Decode everything the PMS5003 has sent since the last call, keeping only the
// newest frame, then update the sample. A missing or silent sensor leaves the
// rest of the monitor working.
void readParticles() {
    while (Serial2.available()) {
        if (pmsDecoder.feed(Serial2.read(), latestParticles)) {
            latestParticlesAt = millis();
            particlesReceived = true;
        }
    }

    unsigned long now = millis();
    static bool warmedUp = false;
    if (now >= PMS_WARM_UP_MS) warmedUp = true;

    sample.hasParticles = warmedUp && particlesReceived &&
        now - latestParticlesAt < PMS_TIMEOUT_MS;
    sample.particles = latestParticles;
}

// =============================
// Setup
// =============================

// Arduino calls setup() once after boot. Start serial logging first so it
// can report problems during hardware initialization.
void setup() {
    Serial.begin(115200);

    // In station mode the ESP32 joins an existing Wi-Fi network. The driver
    // connects in the background and can reconnect after a drop while setup
    // and sensor sampling continue.
    if (WIFI_SSID[0] && TELEMETRY_URL[0]) {
        WiFi.onEvent(logWiFiEvent);
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(true);
        if (WiFi.begin(WIFI_SSID, WIFI_PASSWORD) == WL_CONNECT_FAILED) {
            Serial.println("Telemetry: could not start the Wi-Fi connection");
        }
    }

    // Start the shared I2C bus on the configured GPIOs and set the bus clock.
    Wire.begin(SDA_PIN, SCL_PIN);
    Wire.setClock(100000);

    delay(1500);

    // Initialize the OLED with its internal charge pump. The last argument
    // tells the driver to use the I2C bus initialized above. If the display
    // driver reports a failure, log it and stop setup here.
    if (!display.begin(
        SSD1306_SWITCHCAPVCC,
        OLED_ADDRESS,
        true,
        false
    )) {
        Serial.println("OLED initialization failed!");
        while (true) delay(1000);
    }

    showMessage("Starting air monitor...");

    // Attach the I2C sensor drivers to the shared bus. The SHT41 measures on
    // request, so it needs no further setup.
    scd40.begin(Wire, SCD40_ADDRESS);
    sht41.begin(Wire, SHT41_ADDRESS);

    // The PMS5003 streams a 32-byte frame up to five times a second without
    // being asked. The default 256-byte buffer would overflow while loop()
    // waits for the SCD40, so make room for several seconds of frames.
    Serial2.setRxBufferSize(2048);
    Serial2.begin(9600, SERIAL_8N1, PMS_RX_PIN, PMS_TX_PIN);

    // The SCD40 may still be measuring if the ESP32 reset while the sensor
    // remained powered. Ask it to return to idle before starting a new
    // periodic measurement session, which produces a sample about every 5 seconds.
    scd40.stopPeriodicMeasurement();
    delay(500);

    int16_t error =
        scd40.startPeriodicMeasurement();

    // The driver returns zero for success. If periodic measurement cannot
    // start, report the error on both outputs and stop before entering loop().
    if (error != 0) {
        Serial.printf("SCD40 error: %d\n", error);
        showMessage("SCD40 init error!");
        while (true) delay(1000);
    }

    showMessage("Waiting for data...");
    Serial.println("Air monitor initialized.");

    // Give the SCD40 time to produce its first sample before checking it.
    delay(5000);
}

// =============================
// Main loop
// =============================

// Arduino repeatedly calls loop() after setup() completes. Each pass checks
// whether the SCD40 has a fresh sample before updating the outputs.
void loop() {
    bool dataReady = false;

    int16_t error =
        scd40.getDataReadyStatus(dataReady);

    // A communication error is different from a successful status check
    // that says a measurement is still pending. Let Arduino retry after
    // a one-second pause when the status request itself fails.
    if (error != 0) {
        Serial.printf("SCD40 status error: %d\n", error);
        showMessage("SCD40 status error");
        delay(1000);
        return;
    }

    // Wait a short time and check again on the next pass if the sensor is
    // still measuring.
    if (!dataReady) {
        delay(250);
        return;
    }

    // One read fills all three SCD40 values for the same sample.
    error = scd40.readMeasurement(
        sample.co2,
        sample.scdTemperature,
        sample.scdHumidity
    );

    // Skip this sample if the driver reports an error or the CO2 value is
    // zero. Show the read error on the OLED and let the next pass try again.
    if (error != 0 || sample.co2 == 0) {
        Serial.println("Invalid SCD40 measurement");
        showMessage("SCD40 read error");
        delay(1000);
        return;
    }

    // Read the other sensors. If the SHT41 fails, mark its values as missing so
    // the output functions can still display and send everything else.
    error = sht41.measureHighPrecision(
        sample.shtTemperature,
        sample.shtHumidity
    );
    if (error != 0) {
        Serial.printf("SHT41 error: %d\n", error);
        sample.shtTemperature = NAN;
        sample.shtHumidity = NAN;
    } else {
        sample.shtHumidity = limitHumidity(sample.shtHumidity);
    }

    readParticles();

    // Refresh the OLED and Serial Monitor for every valid sample. The
    // upload function applies its own Wi-Fi and timing checks.
    updateDisplay();
    printMeasurements();
    uploadMeasurements();

    // Wait roughly one SCD40 measurement period before polling again.
    delay(5000);
}
