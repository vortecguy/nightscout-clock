// Telling a Nightscout Clock firmware file apart from the other files people might pick, before and
// while it is written. No Arduino dependencies, so the host tests use it.
#ifndef FIRMWAREIMAGE_H
#define FIRMWAREIMAGE_H

#include <cstddef>
#include <cstdint>
#include <cstring>

// Every build of this firmware carries this text; a file without it is some other firmware.
#define FIRMWARE_MARKER "NightscoutClock-Ulanzi-App-Image"

enum class ImageCheck {
    OK,
    TOO_SHORT,   // under the 48 bytes the checks read
    GZIP,        // a compressed file: the ESP32 takes the plain .bin
    FULL_IMAGE,  // the USB installer's whole-flash image: bootloader, partitions and all
    NOT_APP,     // not an ESP32 program (a filesystem image, a document, ...)
    WRONG_CHIP,  // a program for another ESP32 family chip (S2, S3, C3, ...)
};

// Checks a file's first bytes: an ESP32 app image starts with 0xE9, names its chip (0 = ESP32) at
// byte 12, and has its app description, magic 0xABCD5432, at byte 32.
inline ImageCheck checkImageStart(const uint8_t* data, size_t len) {
    if (len < 48) {
        return ImageCheck::TOO_SHORT;
    }
    if (data[0] == 0x1F && data[1] == 0x8B) {
        return ImageCheck::GZIP;
    }
    // The whole-flash image starts with the 4 KB before the bootloader, left erased.
    if (data[0] == 0xFF) {
        return ImageCheck::FULL_IMAGE;
    }
    if (data[0] != 0xE9 || data[32] != 0x32 || data[33] != 0x54 || data[34] != 0xCD || data[35] != 0xAB) {
        return ImageCheck::NOT_APP;
    }
    if ((data[12] | (data[13] << 8)) != 0) {
        return ImageCheck::WRONG_CHIP;
    }
    return ImageCheck::OK;
}

inline const char* imageCheckMessage(ImageCheck c) {
    switch (c) {
        case ImageCheck::OK:
            return "ok";
        case ImageCheck::TOO_SHORT:
            return "The file is too short to be firmware.";
        case ImageCheck::GZIP:
            return "This is a compressed file. Use the plain .bin file.";
        case ImageCheck::FULL_IMAGE:
            return "This is the complete USB image. Use the update file (…-update.bin) instead.";
        case ImageCheck::NOT_APP:
            return "This is not ESP32 firmware.";
        case ImageCheck::WRONG_CHIP:
            return "This firmware is for a different chip.";
    }
    return "Unknown file.";
}

// Looks for FIRMWARE_MARKER in data that arrives in pieces. The marker's first character appears
// nowhere else in it, so a mismatch can restart the match at that byte.
class MarkerScanner {
public:
    void feed(const uint8_t* data, size_t len) {
        static const char marker[] = FIRMWARE_MARKER;
        const size_t n = sizeof(marker) - 1;
        for (size_t i = 0; i < len && !found_; i++) {
            if (data[i] == static_cast<uint8_t>(marker[matched_])) {
                if (++matched_ == n) {
                    found_ = true;
                }
            } else {
                matched_ = data[i] == static_cast<uint8_t>(marker[0]) ? 1 : 0;
            }
        }
    }
    bool found() const { return found_; }

private:
    size_t matched_ = 0;
    bool found_ = false;
};

#endif  // FIRMWAREIMAGE_H
