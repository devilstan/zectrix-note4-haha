#ifndef ZECTRIX_IMAGE_STORE_H_
#define ZECTRIX_IMAGE_STORE_H_

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

esp_err_t SaveImage(const uint8_t* image, size_t size);
esp_err_t LoadImage(uint8_t* image, size_t size);

#endif  // ZECTRIX_IMAGE_STORE_H_
