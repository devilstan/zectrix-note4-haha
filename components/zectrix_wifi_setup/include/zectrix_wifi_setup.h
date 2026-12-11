#ifndef ZECTRIX_WIFI_SETUP_H_
#define ZECTRIX_WIFI_SETUP_H_

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

esp_err_t zectrix_wifi_setup_start(bool* connected, char* setup_ssid,
                                   size_t setup_ssid_size,
                                   const char** setup_password);
bool zectrix_wifi_setup_phone_connected(void);
esp_err_t zectrix_wifi_setup_clear_credentials(void);

esp_err_t zectrix_wifi_image_start(char* ssid, size_t ssid_size,
                                    char* password, size_t password_size);
esp_err_t zectrix_wifi_image_stop(void);
bool zectrix_wifi_image_take(uint8_t** image);
void zectrix_wifi_image_complete(esp_err_t result);

#endif  // ZECTRIX_WIFI_SETUP_H_