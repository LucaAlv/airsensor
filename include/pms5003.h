#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Particle mass concentrations in micrograms per cubic metre.
struct ParticleReading {
    uint16_t pm1_0;
    uint16_t pm2_5;
    uint16_t pm10;
};

// Turns the PMS5003's continuous serial stream into readings, one byte at a time.
class Pms5003Decoder {
public:
    // Returns true when this byte completes a frame, and then fills in reading.
    bool feed(uint8_t byte, ParticleReading& reading) {
        // Every frame starts with 0x42 0x4D. Skip anything else, but treat a
        // repeated 0x42 as a possible new start.
        if (length == 1 && byte != 0x4D) length = 0;
        if (length == 0 && byte != 0x42) return false;

        frame[length++] = byte;
        if (length < FRAME_SIZE) return false;

        // The last word is the sum of all bytes before it.
        uint16_t sum = 0;
        for (size_t i = 0; i < FRAME_SIZE - 2; i++) sum += frame[i];
        if (sum != word(FRAME_SIZE - 2)) {
            resync();
            return false;
        }
        length = 0;

        reading = {word(10), word(12), word(14)};
        return true;
    }

private:
    static constexpr size_t FRAME_SIZE = 32;

    uint16_t word(size_t offset) const {
        return static_cast<uint16_t>(frame[offset] << 8 | frame[offset + 1]);
    }

    // Lost bytes can leave the start of a good frame inside a bad one. Keep
    // everything from the next possible header instead of discarding it all.
    void resync() {
        size_t start = 1;
        while (start < FRAME_SIZE &&
               !(frame[start] == 0x42 &&
                 (start + 1 == FRAME_SIZE || frame[start + 1] == 0x4D))) {
            start++;
        }
        length = FRAME_SIZE - start;
        memmove(frame, frame + start, length);
    }

    uint8_t frame[FRAME_SIZE] = {};
    size_t length = 0;
};
