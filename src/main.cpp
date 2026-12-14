#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <SensirionI2cScd4x.h>
#include <DHT.h>
#include <WiFi.h>
#include <HTTPClient.h>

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

#define SDA_PIN 21
#define SCL_PIN 22

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_ADDRESS 0x3C
#define OLED_RESET -1

#define SCD40_ADDRESS 0x62

#define DHT_PIN 4
#define DHT_TYPE DHT11

// =============================
// Device instances
// =============================

Adafruit_SSD1306 display(
    SCREEN_WIDTH,
    SCREEN_HEIGHT,
    &Wire,
    OLED_RESET,
    100000,
    100000
);

SensirionI2cScd4x scd40;
DHT dht(DHT_PIN, DHT_TYPE);

// =============================
// Measurement variables
// =============================

uint16_t co2 = 0;

float scdTemperature = 0;
float scdHumidity = 0;

float dhtTemperature = 0;
float dhtHumidity = 0;

// =============================
// CO2 classification
// =============================

const char* getAirQuality(uint16_t ppm) {
    if (ppm < 800)  return "GOOD";
    if (ppm < 1000) return "FAIR";
    if (ppm < 1500) return "POOR";
    return "VENT!";
}

// =============================
// OLED message
// =============================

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

void updateDisplay() {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    // Header
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.print("AIR MONITOR");

    const char* quality = getAirQuality(co2);

    display.setCursor(
        128 - strlen(quality) * 6, 0
    );
    display.print(quality);

    display.drawFastHLine(
        0, 9, 128, SSD1306_WHITE
    );

    // Large CO2 reading
    display.setTextSize(3);
    display.setCursor(0, 12);
    display.print(co2);

    display.setTextSize(1);
    display.setCursor(104, 26);
    display.print("ppm");

    // CO2 progress bar: 400-2000 ppm
    int barWidth = map(co2, 400, 2000, 0, 124);
    barWidth = constrain(barWidth, 0, 124);

    display.drawRect(
        0, 38, 128, 7, SSD1306_WHITE
    );

    display.fillRect(
        2, 40, barWidth, 3, SSD1306_WHITE
    );

    // SCD40 temperature and humidity
    display.setCursor(0, 47);
    display.printf(
        "SCD: %.1fC %.1f%%",
        scdTemperature,
        scdHumidity
    );

    // DHT22 temperature and humidity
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

    // Transfer buffer to OLED
    display.display();
}

// =============================
// Serial monitor output
// =============================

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

String jsonNumber(float value) {
    return isfinite(value) ? String(value, 2) : String("null");
}

void uploadMeasurements() {
    if (!WIFI_SSID[0] || !TELEMETRY_URL[0]) return;

    constexpr unsigned long uploadInterval = 30000;
    static unsigned long lastAttempt = millis() - uploadInterval;
    unsigned long now = millis();
    if (now - lastAttempt < uploadInterval) return;
    lastAttempt = now;

    if (WiFi.status() != WL_CONNECTED) {
        WiFi.reconnect();
        return;
    }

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
    if (length < 0 || static_cast<size_t>(length) >= sizeof(payload)) return;

    WiFiClient connection;
    HTTPClient http;
    if (!http.begin(connection, TELEMETRY_URL)) {
        Serial.println("Telemetry URL is invalid");
        return;
    }

    http.setConnectTimeout(1000);
    http.setTimeout(1000);
    http.addHeader("Content-Type", "application/json");
    int status = http.POST(payload);
    http.end();
    Serial.printf("Telemetry: %s (%d)\n", status == 201 ? "saved" : "upload failed", status);
}

// =============================
// Setup
// =============================

void setup() {
    Serial.begin(115200);

    if (WIFI_SSID[0] && TELEMETRY_URL[0]) {
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(true);
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    }

    Wire.begin(SDA_PIN, SCL_PIN);
    Wire.setClock(100000);

    delay(1500);

    // Initialize OLED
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

    // Initialize DHT22
    dht.begin();

    // Initialize SCD40
    scd40.begin(Wire, SCD40_ADDRESS);

    scd40.stopPeriodicMeasurement();
    delay(500);

    int16_t error =
        scd40.startPeriodicMeasurement();

    if (error != 0) {
        Serial.printf("SCD40 error: %d\n", error);
        showMessage("SCD40 init error!");
        while (true) delay(1000);
    }

    showMessage("Waiting for data...");
    Serial.println("Air monitor initialized.");

    delay(5000);
}

// =============================
// Main loop
// =============================

void loop() {
    bool dataReady = false;

    int16_t error =
        scd40.getDataReadyStatus(dataReady);

    if (error != 0) {
        Serial.printf("SCD40 status error: %d\n", error);
        showMessage("SCD40 status error");
        delay(1000);
        return;
    }

    if (!dataReady) {
        delay(250);
        return;
    }

    error = scd40.readMeasurement(
        co2,
        scdTemperature,
        scdHumidity
    );

    if (error != 0 || co2 == 0) {
        Serial.println("Invalid SCD40 measurement");
        showMessage("SCD40 read error");
        delay(1000);
        return;
    }

    // Read DHT22
    dhtTemperature = dht.readTemperature();
    dhtHumidity = dht.readHumidity();

    // Update outputs
    updateDisplay();
    printMeasurements();
    uploadMeasurements();

    delay(5000);
}
