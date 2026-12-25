#include <unity.h>
#include "telemetry_payload.h"

Sample completeSample() {
    Sample sample;
    sample.co2 = 742;
    sample.scdTemperature = 22.4f;
    sample.scdHumidity = 41.25f;
    sample.shtTemperature = 21.3f;
    sample.shtHumidity = 44.6f;
    sample.hasParticles = true;
    sample.particles = {5, 9, 12};
    return sample;
}

void setUp() {}
void tearDown() {}

void test_sends_every_sensor_in_the_receivers_format() {
    char payload[256];
    TEST_ASSERT_TRUE(formatPayload(completeSample(), payload, sizeof(payload)));
    TEST_ASSERT_EQUAL_STRING(
        "{\"co2_ppm\":742,"
        "\"scd_temperature_c\":22.40,\"scd_humidity_pct\":41.25,"
        "\"sht_temperature_c\":21.30,\"sht_humidity_pct\":44.60,"
        "\"pm1_0_ug_m3\":5,\"pm2_5_ug_m3\":9,\"pm10_ug_m3\":12}",
        payload
    );
}

void test_sends_null_for_sensors_that_failed() {
    Sample sample = completeSample();
    sample.shtTemperature = NAN;
    sample.shtHumidity = NAN;
    sample.hasParticles = false;

    char payload[256];
    TEST_ASSERT_TRUE(formatPayload(sample, payload, sizeof(payload)));
    TEST_ASSERT_EQUAL_STRING(
        "{\"co2_ppm\":742,"
        "\"scd_temperature_c\":22.40,\"scd_humidity_pct\":41.25,"
        "\"sht_temperature_c\":null,\"sht_humidity_pct\":null,"
        "\"pm1_0_ug_m3\":null,\"pm2_5_ug_m3\":null,\"pm10_ug_m3\":null}",
        payload
    );
}

void test_refuses_to_send_truncated_json() {
    char payload[64];
    TEST_ASSERT_FALSE(formatPayload(completeSample(), payload, sizeof(payload)));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_sends_every_sensor_in_the_receivers_format);
    RUN_TEST(test_sends_null_for_sensors_that_failed);
    RUN_TEST(test_refuses_to_send_truncated_json);
    return UNITY_END();
}
