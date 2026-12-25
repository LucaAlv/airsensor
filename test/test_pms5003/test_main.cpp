#include <unity.h>
#include <vector>
#include "pms5003.h"

using Bytes = std::vector<uint8_t>;

// One frame as laid out in the PMS5003 datasheet. The factory-calibration
// values (7, 12, 16) come before the atmospheric values (5, 9, 12) that the
// monitor reports. The first 30 bytes add up to 729, which is 0x02D9.
const Bytes FRAME = {
    0x42, 0x4D, 0x00, 0x1C,
    0x00, 0x07, 0x00, 0x0C, 0x00, 0x10,
    0x00, 0x05, 0x00, 0x09, 0x00, 0x0C,
    0x04, 0xB0, 0x01, 0x5E, 0x00, 0x3C, 0x00, 0x08, 0x00, 0x02, 0x00, 0x01,
    0x97, 0x00,
    0x02, 0xD9,
};

Bytes operator+(Bytes left, const Bytes& right) {
    left.insert(left.end(), right.begin(), right.end());
    return left;
}

std::vector<ParticleReading> decode(const Bytes& stream) {
    Pms5003Decoder decoder;
    std::vector<ParticleReading> readings;
    ParticleReading reading;
    for (uint8_t byte : stream) {
        if (decoder.feed(byte, reading)) readings.push_back(reading);
    }
    return readings;
}

void setUp() {}
void tearDown() {}

void test_reports_atmospheric_concentrations() {
    auto readings = decode(FRAME);
    TEST_ASSERT_EQUAL(1, readings.size());
    TEST_ASSERT_EQUAL_UINT16(5, readings[0].pm1_0);
    TEST_ASSERT_EQUAL_UINT16(9, readings[0].pm2_5);
    TEST_ASSERT_EQUAL_UINT16(12, readings[0].pm10);
}

void test_finds_a_frame_after_joining_mid_stream() {
    // Ends in 0x42 so that a lone start byte directly precedes the real header.
    auto readings = decode(Bytes{0x00, 0x09, 0x42, 0x10, 0x42} + FRAME);
    TEST_ASSERT_EQUAL(1, readings.size());
    TEST_ASSERT_EQUAL_UINT16(9, readings[0].pm2_5);
}

void test_ignores_a_corrupted_frame() {
    Bytes corrupted = FRAME;
    corrupted[13] = 0xFF;
    auto readings = decode(corrupted + FRAME);
    TEST_ASSERT_EQUAL(1, readings.size());
    TEST_ASSERT_EQUAL_UINT16(9, readings[0].pm2_5);
}

void test_recovers_the_frame_that_follows_a_truncated_one() {
    Bytes truncated(FRAME.begin(), FRAME.begin() + 20);
    truncated[13] = 0x63;
    auto readings = decode(truncated + FRAME);
    TEST_ASSERT_EQUAL(1, readings.size());
    TEST_ASSERT_EQUAL_UINT16(9, readings[0].pm2_5);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_reports_atmospheric_concentrations);
    RUN_TEST(test_finds_a_frame_after_joining_mid_stream);
    RUN_TEST(test_ignores_a_corrupted_frame);
    RUN_TEST(test_recovers_the_frame_that_follows_a_truncated_one);
    return UNITY_END();
}
