#pragma once

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "pms5003.h"

// The latest reading from every sensor. A sensor that failed to report leaves
// NaN in its fields, or hasParticles set to false for the PMS5003.
struct Sample {
    uint16_t co2 = 0;
    float scdTemperature = NAN;
    float scdHumidity = NAN;
    float shtTemperature = NAN;
    float shtHumidity = NAN;
    bool hasParticles = false;
    ParticleReading particles = {};
};

// One JSON number, or null for a missing value because JSON cannot express NaN.
struct JsonNumber {
    char text[16];

    JsonNumber(bool available, double value, int decimals) {
        if (available && isfinite(value)) {
            snprintf(text, sizeof(text), "%.*f", decimals, value);
        } else {
            snprintf(text, sizeof(text), "null");
        }
    }
};

// Write the sample as the JSON object that the receiver's API expects. Returns
// false if it does not fit, so that only complete JSON is ever sent.
inline bool formatPayload(const Sample& sample, char* buffer, size_t size) {
    int length = snprintf(
        buffer,
        size,
        "{\"co2_ppm\":%u,"
        "\"scd_temperature_c\":%s,\"scd_humidity_pct\":%s,"
        "\"sht_temperature_c\":%s,\"sht_humidity_pct\":%s,"
        "\"pm1_0_ug_m3\":%s,\"pm2_5_ug_m3\":%s,\"pm10_ug_m3\":%s}",
        static_cast<unsigned>(sample.co2),
        JsonNumber(true, sample.scdTemperature, 2).text,
        JsonNumber(true, sample.scdHumidity, 2).text,
        JsonNumber(true, sample.shtTemperature, 2).text,
        JsonNumber(true, sample.shtHumidity, 2).text,
        JsonNumber(sample.hasParticles, sample.particles.pm1_0, 0).text,
        JsonNumber(sample.hasParticles, sample.particles.pm2_5, 0).text,
        JsonNumber(sample.hasParticles, sample.particles.pm10, 0).text
    );
    return length >= 0 && static_cast<size_t>(length) < size;
}
