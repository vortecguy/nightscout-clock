// Host tests for FirmwareImage.h: which files the update takes.
#include <cassert>
#include <cstdio>
#include <cstring>

#include "FirmwareImage.h"

static void appStart(uint8_t* b) {
    memset(b, 0, 64);
    b[0] = 0xE9;
    b[32] = 0x32;
    b[33] = 0x54;
    b[34] = 0xCD;
    b[35] = 0xAB;
}

static void imageStarts() {
    uint8_t b[64];
    appStart(b);
    assert(checkImageStart(b, 64) == ImageCheck::OK);
    assert(checkImageStart(b, 47) == ImageCheck::TOO_SHORT);
    b[12] = 9;  // ESP32-S3
    assert(checkImageStart(b, 64) == ImageCheck::WRONG_CHIP);
    appStart(b);
    b[35] = 0;
    assert(checkImageStart(b, 64) == ImageCheck::NOT_APP);
    memset(b, 0xFF, 64);
    assert(checkImageStart(b, 64) == ImageCheck::FULL_IMAGE);
    b[0] = 0x1F;
    b[1] = 0x8B;
    assert(checkImageStart(b, 64) == ImageCheck::GZIP);
    memcpy(b, "littlefs", 8);
    assert(checkImageStart(b, 64) == ImageCheck::NOT_APP);
}

static void markerAcrossPieces() {
    const char* text = "xxNNightscoutClock-Ulanzi-App-Imagexx";
    for (size_t cut = 0; cut <= strlen(text); cut++) {
        MarkerScanner s;
        s.feed(reinterpret_cast<const uint8_t*>(text), cut);
        s.feed(reinterpret_cast<const uint8_t*>(text) + cut, strlen(text) - cut);
        assert(s.found());
    }
    MarkerScanner s;
    const char* other = "NightscoutClock-Ulanzi-App-Imag NightscoutClock";
    s.feed(reinterpret_cast<const uint8_t*>(other), strlen(other));
    assert(!s.found());
}

int main() {
    imageStarts();
    markerAcrossPieces();
    std::puts("test_firmware_image: all passed");
    return 0;
}
