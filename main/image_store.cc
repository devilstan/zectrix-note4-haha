#include "image_store.h"

#include <array>
#include <cstdint>

#include "esp_log.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "zectrix_epd.h"

namespace {

constexpr char kTag[] = "image_store";
constexpr uint32_t kMagic = 0x31474d49;
constexpr uint32_t kVersion = 1;
constexpr size_t kSlotSize = 0x10000;
constexpr size_t kDataOffset = 0x1000;
static_assert(kDataOffset + ZECTRIX_EPD_4BPP_FRAME_BYTES <= kSlotSize);

struct Header {
    uint32_t magic;
    uint32_t version;
    uint32_t generation;
    uint32_t crc;
};

struct Slot {
    bool valid = false;
    uint32_t generation = 0;
};

const esp_partition_t* ImagePartition() {
    return esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                    ESP_PARTITION_SUBTYPE_ANY, "image");
}

esp_err_t CheckSlot(const esp_partition_t* partition, size_t slot, Slot* result) {
    Header header = {};
    const size_t base = slot * kSlotSize;
    esp_err_t error = esp_partition_read(partition, base, &header, sizeof(header));
    if (error != ESP_OK) return error;
    if (header.magic == UINT32_MAX && header.version == UINT32_MAX) {
        return ESP_OK;
    }
    if (header.magic != kMagic || header.version != kVersion) {
        ESP_LOGW(kTag, "image slot %u has an invalid header",
                 static_cast<unsigned>(slot));
        return ESP_OK;
    }
    std::array<uint8_t, 256> buffer = {};
    uint32_t crc = 0;
    for (size_t offset = 0; offset < ZECTRIX_EPD_4BPP_FRAME_BYTES;) {
        const size_t remaining = ZECTRIX_EPD_4BPP_FRAME_BYTES - offset;
        const size_t length = remaining < buffer.size() ? remaining : buffer.size();
        error = esp_partition_read(partition, base + kDataOffset + offset,
                                   buffer.data(), length);
        if (error != ESP_OK) return error;
        crc = esp_rom_crc32_le(crc, buffer.data(), length);
        offset += length;
    }
    if (crc != header.crc) {
        ESP_LOGW(kTag, "image slot %u failed CRC", static_cast<unsigned>(slot));
        return ESP_OK;
    }
    result->valid = true;
    result->generation = header.generation;
    return ESP_OK;
}

esp_err_t FindLatest(const esp_partition_t* partition, Slot (&slots)[2],
                     int* latest) {
    if (partition == nullptr || partition->size < 2 * kSlotSize) {
        return ESP_ERR_NOT_FOUND;
    }
    for (size_t i = 0; i < 2; ++i) {
        const esp_err_t error = CheckSlot(partition, i, &slots[i]);
        if (error != ESP_OK) return error;
    }
    *latest = -1;
    if (slots[0].valid) *latest = 0;
    if (slots[1].valid &&
        (*latest < 0 ||
         static_cast<int32_t>(slots[1].generation - slots[0].generation) > 0)) {
        *latest = 1;
    }
    return ESP_OK;
}

}  // namespace

esp_err_t SaveImage(const uint8_t* image, size_t size) {
    if (image == nullptr || size != ZECTRIX_EPD_4BPP_FRAME_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }
    const esp_partition_t* partition = ImagePartition();
    Slot slots[2] = {};
    int latest = -1;
    esp_err_t error = FindLatest(partition, slots, &latest);
    if (error != ESP_OK) return error;
    const int target = latest == 0 ? 1 : 0;
    const size_t base = static_cast<size_t>(target) * kSlotSize;
    const uint32_t crc = esp_rom_crc32_le(0, image, size);
    const Header header = {kMagic, kVersion,
                           latest < 0 ? 1U : slots[latest].generation + 1U,
                           crc};
    error = esp_partition_erase_range(partition, base, kSlotSize);
    if (error == ESP_OK) {
        error = esp_partition_write(partition, base + kDataOffset, image, size);
    }
    if (error != ESP_OK) return error;

    std::array<uint8_t, 256> buffer = {};
    uint32_t written_crc = 0;
    for (size_t offset = 0; offset < size;) {
        const size_t length = size - offset < buffer.size()
                                  ? size - offset : buffer.size();
        error = esp_partition_read(partition, base + kDataOffset + offset,
                                   buffer.data(), length);
        if (error != ESP_OK) return error;
        written_crc = esp_rom_crc32_le(written_crc, buffer.data(), length);
        offset += length;
    }
    if (written_crc != crc) return ESP_ERR_INVALID_CRC;
    return esp_partition_write(partition, base, &header, sizeof(header));
}

esp_err_t LoadImage(uint8_t* image, size_t size) {
    if (image == nullptr || size != ZECTRIX_EPD_4BPP_FRAME_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }
    const esp_partition_t* partition = ImagePartition();
    Slot slots[2] = {};
    int latest = -1;
    const esp_err_t error = FindLatest(partition, slots, &latest);
    if (error != ESP_OK) return error;
    if (latest < 0) return ESP_ERR_NOT_FOUND;
    return esp_partition_read(partition, static_cast<size_t>(latest) * kSlotSize +
                                kDataOffset, image, size);
}
