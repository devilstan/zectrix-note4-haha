#ifndef ZECTRIX_WIFI_SETUP_H_
#define ZECTRIX_WIFI_SETUP_H_

#include <cstddef>

#include "esp_err.h"

esp_err_t zectrix_wifi_setup_start(bool* connected, char* setup_ssid,
                                   size_t setup_ssid_size);
bool zectrix_wifi_setup_phone_connected(void);
esp_err_t zectrix_wifi_setup_clear_credentials(void);

#endif  // ZECTRIX_WIFI_SETUP_H_