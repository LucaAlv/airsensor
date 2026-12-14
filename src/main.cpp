// This air monitor reads CO2, temperature, and humidity, then shows the latest
// sample on the OLED and in the Serial Monitor. When Wi-Fi is configured, it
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
#include <DHT.h>
#include <WiFi.h>
#include <HTTPClient.h>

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

// The OLED and SCD40 share the ESP32's two I2C wires. SDA carries data and
// SCL carries the clock that synchronizes each transfer.
#define SDA_PIN 21
#define SCL_PIN 22

// Screen dimensions are in pixels. The reset value of -1 tells the display
// driver to skip toggling a dedicated OLED reset GPIO.
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_ADDRESS 0x3C
#define OLED_RESET -1

// The OLED uses address 0x3C and the SCD40 uses 0x62, so the ESP32 can select
// either device over the same pair of wires.
#define SCD40_ADDRESS 0x62

// The DHT sensor uses its own data pin. DHT_TYPE tells the library how to
// decode that sensor's readings. This build selects DHT11, although the
// existing Serial Monitor label says "DHT22".
#define DHT_PIN 4
#define DHT_TYPE DHT11

// =============================
// Device instances
// =============================

// The display driver uses the same Wire object as the SCD40. The final two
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
DHT dht(DHT_PIN, DHT_TYPE);

// =============================
// Measurement variables
// =============================

// These variables hold the latest readings for the display, serial output,
// and upload functions. CO2 is an unsigned 16-bit value in parts per million.
// Both sensors report temperature in degrees Celsius and relative humidity
// as a percentage. A DHT read failure can produce NaN (not a number).
uint16_t co2 = 0;

float scdTemperature = 0;
float scdHumidity = 0;

float dhtTemperature = 0;
float dhtHumidity = 0;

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

    const char* quality = getAirQuality(co2);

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
    display.print(co2);

    display.setTextSize(1);
    display.setCursor(104, 26);
    display.print("ppm");

    // Translate 400–2000 ppm into a bar width of 0–124 pixels. The extra space
    // inside the 128-pixel outline provides a margin on either side. Clamp
    // values outside the displayed range so the fill stays within the frame.
    int barWidth = map(co2, 400, 2000, 0, 124);
    barWidth = constrain(barWidth, 0, 124);

    display.drawRect(
        0, 38, 128, 7, SSD1306_WHITE
    );

    display.fillRect(
        2, 40, barWidth, 3, SSD1306_WHITE
    );

    // Place the SCD40 temperature and humidity below the bar. The format
    // prints one decimal place and uses %% to display a literal percent sign.
    display.setCursor(0, 47);
    display.printf(
        "SCD: %.1fC %.1f%%",
        scdTemperature,
        scdHumidity
    );

    // Put the second sensor on the bottom row. If either DHT reading failed,
    // use an error message for that row while still showing the SCD40 data.
    display.setCursor(0, 56);

    if (isnan(dhtTemperature) || isnan(dhtHumidity)) {
        display.print("DHT: Read error");
    } else {
        display.printf(
            "DHT: %.1fC %.1f%%",
            dhtTemperature,
            dhtHumidity
        );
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

    Serial.printf("CO2: %u ppm\n", co2);

    Serial.printf(
        "SCD40: %.2f C | %.2f %% RH\n",
        scdTemperature,
        scdHumidity
    );

    Serial.printf(
        "DHT22: %.2f C | %.2f %% RH\n",
        dhtTemperature,
        dhtHumidity
    );

    Serial.printf(
        "Ventilation: %s\n",
        getAirQuality(co2)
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

// Format a finite sensor value with two decimal places. JSON has no numeric
// representation for NaN or infinity, so encode a missing reading as null.
// This lets the Pi store the SCD40 readings even when the DHT read failed.
String jsonNumber(float value) {
    return isfinite(value) ? String(value, 2) : String("null");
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
    char payload[192];
    int length = snprintf(
        payload,
        sizeof(payload),
        "{\"co2_ppm\":%u,\"scd_temperature_c\":%s,\"scd_humidity_pct\":%s,"
        "\"dht_temperature_c\":%s,\"dht_humidity_pct\":%s}",
        static_cast<unsigned>(co2),
        jsonNumber(scdTemperature).c_str(),
        jsonNumber(scdHumidity).c_str(),
        jsonNumber(dhtTemperature).c_str(),
        jsonNumber(dhtHumidity).c_str()
    );
    // snprintf reports the length it wanted to write, excluding the final
    // null byte. Reject errors and lengths at least as large as the buffer
    // so only complete JSON strings reach the receiver.
    if (length < 0 || static_cast<size_t>(length) >= sizeof(payload)) return;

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

    // Prepare the GPIO used by the configured DHT sensor.
    dht.begin();

    // Attach the SCD40 driver to the shared I2C bus at the sensor's address.
    scd40.begin(Wire, SCD40_ADDRESS);

    // The sensor may still be measuring if the ESP32 reset while the sensor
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

    // One read fills all three SCD40 variables for the same sample.
    error = scd40.readMeasurement(
        co2,
        scdTemperature,
        scdHumidity
    );

    // Skip this sample if the driver reports an error or the CO2 value is
    // zero. Show the read error on the OLED and let the next pass try again.
    if (error != 0 || co2 == 0) {
        Serial.println("Invalid SCD40 measurement");
        showMessage("SCD40 read error");
        delay(1000);
        return;
    }

    // Read the second sensor for comparison. These back-to-back library
    // calls normally use the same DHT sample. The output functions handle
    // missing DHT values and can still display or send valid SCD40 readings.
    dhtTemperature = dht.readTemperature();
    dhtHumidity = dht.readHumidity();

    // Refresh the OLED and Serial Monitor for every valid sample. The
    // upload function applies its own Wi-Fi and timing checks.
    updateDisplay();
    printMeasurements();
    uploadMeasurements();

    // Wait roughly one SCD40 measurement period before polling again.
    delay(5000);
}
