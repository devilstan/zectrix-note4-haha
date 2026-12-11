#include <cstddef>
#include <cstdint>

#include "esp_partition.h"
#include "image_store.h"

namespace {
uint8_t flash[131072], first[60000], second[60000], output[60000];
esp_partition_t partition = {sizeof(flash)};
bool missing = false, fail_data = false, fail_header = false, fail_read = false;

void Fill(void* ptr, uint8_t value, size_t size) {
    auto* data = static_cast<uint8_t*>(ptr);
    for (size_t i = 0; i < size; ++i) data[i] = value;
}

void Copy(void* dest, const void* src, size_t size) {
    auto* d = static_cast<uint8_t*>(dest);
    const auto* s = static_cast<const uint8_t*>(src);
    for (size_t i = 0; i < size; ++i) d[i] = s[i];
}

bool Equal(const uint8_t* a, const uint8_t* b) {
    for (size_t i = 0; i < 60000; ++i) {
        if (a[i] != b[i]) return false;
    }
    return true;
}
}  // namespace

#ifdef TEST_WASM
extern "C" void* memset(void* ptr, int value, size_t size) {
    Fill(ptr, static_cast<uint8_t>(value), size);
    return ptr;
}
#endif

extern "C" const esp_partition_t* esp_partition_find_first(int, int, const char*) {
    return missing ? nullptr : &partition;
}

extern "C" esp_err_t esp_partition_read(const esp_partition_t*, size_t offset,
                                          void* data, size_t size) {
    if (fail_read) {
        fail_read = false;
        return ESP_FAIL;
    }
    if (offset + size > sizeof(flash)) return ESP_FAIL;
    Copy(data, flash + offset, size);
    return ESP_OK;
}

extern "C" esp_err_t esp_partition_erase_range(const esp_partition_t*,
                                                 size_t offset, size_t size) {
    if (offset + size > sizeof(flash)) return ESP_FAIL;
    Fill(flash + offset, 0xff, size);
    return ESP_OK;
}

extern "C" esp_err_t esp_partition_write(const esp_partition_t*, size_t offset,
                                           const void* data, size_t size) {
    if (offset + size > sizeof(flash)) return ESP_FAIL;
    const auto* source = static_cast<const uint8_t*>(data);
    if ((size == 60000 && fail_data) || (size == 16 && fail_header)) {
        fail_data = false;
        fail_header = false;
        for (size_t i = 0; i < 4; ++i) flash[offset + i] &= source[i];
        return ESP_FAIL;
    }
    for (size_t i = 0; i < size; ++i) {
        if ((flash[offset + i] & source[i]) != source[i]) return ESP_FAIL;
        flash[offset + i] &= source[i];
    }
    return ESP_OK;
}

extern "C" uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t* data,
                                       uint32_t size) {
    for (uint32_t i = 0; i < size; ++i) crc = crc * 33U + data[i];
    return crc;
}

extern "C" int run_tests() {
    Fill(flash, 0xff, sizeof(flash));
    for (size_t i = 0; i < 60000; ++i) {
        first[i] = static_cast<uint8_t>(i);
        second[i] = static_cast<uint8_t>(i * 7);
    }
    if (LoadImage(output, sizeof(output)) != ESP_ERR_NOT_FOUND) return 1;
    if (SaveImage(nullptr, sizeof(first)) != ESP_ERR_INVALID_ARG ||
        SaveImage(first, sizeof(first) - 1) != ESP_ERR_INVALID_ARG) return 2;
    if (SaveImage(first, sizeof(first)) != ESP_OK ||
        LoadImage(output, sizeof(output)) != ESP_OK || !Equal(first, output)) return 3;
    fail_data = true;
    if (SaveImage(second, sizeof(second)) != ESP_FAIL ||
        LoadImage(output, sizeof(output)) != ESP_OK || !Equal(first, output)) return 4;
    fail_header = true;
    if (SaveImage(second, sizeof(second)) != ESP_FAIL ||
        LoadImage(output, sizeof(output)) != ESP_OK || !Equal(first, output)) return 5;
    if (SaveImage(second, sizeof(second)) != ESP_OK ||
        LoadImage(output, sizeof(output)) != ESP_OK || !Equal(second, output)) return 6;
    flash[65536 + 4096] ^= 1;
    if (LoadImage(output, sizeof(output)) != ESP_OK || !Equal(first, output)) return 7;
    if (SaveImage(second, sizeof(second)) != ESP_OK ||
        LoadImage(output, sizeof(output)) != ESP_OK || !Equal(second, output)) return 8;
    fail_read = true;
    if (LoadImage(output, sizeof(output)) != ESP_FAIL) return 9;
    missing = true;
    if (SaveImage(first, sizeof(first)) != ESP_ERR_NOT_FOUND) return 10;
    return 0;
}

#ifndef TEST_WASM
int main() { return run_tests(); }
#endif
