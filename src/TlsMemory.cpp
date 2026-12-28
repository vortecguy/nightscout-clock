#include "TlsMemory.h"

#include <esp_heap_caps.h>
#include <mbedtls/platform.h>

#include "globals.h"

static volatile uint32_t failedCount = 0;

// Survives a software restart (not a power loss), so the next start can tell it was this one.
static constexpr uint32_t OUT_OF_MEMORY_MARK = 0x7150EE01;
RTC_NOINIT_ATTR static uint32_t restartMark;
static bool restartedOutOfMemory = false;

// An open connection holds its two record buffers of about 17 KB each; the WiFi supplicant's own
// mbedTLS use stays far below this.
static constexpr size_t CONNECTION_BYTES = 16 * 1024;

static constexpr unsigned long NO_RESTART_AFTER_START_MS = 10UL * 60UL * 1000UL;

// What mbedTLS uses without the wrapper (CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC).
static constexpr uint32_t CAPS = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

// The WiFi task's WPA supplicant uses mbedTLS too.
static portMUX_TYPE countLock = portMUX_INITIALIZER_UNLOCKED;
static size_t bytesInUse = 0;
static size_t peakBytes = 0;

static void countBlock(void* p, bool allocated) {
    size_t size = heap_caps_get_allocated_size(p);
    portENTER_CRITICAL(&countLock);
    if (allocated) {
        bytesInUse += size;
        if (bytesInUse > peakBytes) {
            peakBytes = bytesInUse;
        }
    } else {
        bytesInUse = size > bytesInUse ? 0 : bytesInUse - size;
    }
    portEXIT_CRITICAL(&countLock);
}

static void* tlsCalloc(size_t count, size_t size) {
    void* p = heap_caps_calloc(count, size, CAPS);
    if (p == nullptr) {
        if (count != 0 && size != 0) {
            failedCount++;
        }
        return p;
    }
    countBlock(p, true);
    return p;
}

static void tlsFree(void* p) {
    if (p == nullptr) {
        return;
    }
    countBlock(p, false);
    heap_caps_free(p);
}

void TlsMemory::setup() {
    restartedOutOfMemory = restartMark == OUT_OF_MEMORY_MARK;
    restartMark = 0;
    mbedtls_platform_set_calloc_free(tlsCalloc, tlsFree);
}

bool TlsMemory::connectionOpen() {
    portENTER_CRITICAL(&countLock);
    const size_t inUse = bytesInUse;
    portEXIT_CRITICAL(&countLock);
    return inUse >= CONNECTION_BYTES;
}

bool TlsMemory::lastRestartWasOutOfMemory() { return restartedOutOfMemory; }

void TlsMemory::restartIfOutOfMemory() {
    if (failedCount == 0 || millis() < NO_RESTART_AFTER_START_MS) {
        return;
    }
    DEBUG_PRINTF(
        "TLS could not get memory (%u failed allocations, free heap %u, largest block %u), restarting",
        failedCount, heap_caps_get_free_size(MALLOC_CAP_8BIT),
        heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    delay(500);  // let the serial output finish
    restartMark = OUT_OF_MEMORY_MARK;
    ESP.restart();
}

#ifdef DEBUG_MEMORY
String TlsMemory::stats() {
    portENTER_CRITICAL(&countLock);
    size_t inUse = bytesInUse;
    size_t peak = peakBytes;
    peakBytes = bytesInUse;
    portEXIT_CRITICAL(&countLock);
    char buf[96];
    snprintf(
        buf, sizeof(buf), "TLS memory in use %u, peak %u, allocation failures %u", inUse, peak,
        failedCount);
    return String(buf);
}
#endif
