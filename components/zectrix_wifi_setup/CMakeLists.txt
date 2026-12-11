idf_component_register(
    SRCS "zectrix_wifi_setup.cc"
    INCLUDE_DIRS "include"
    REQUIRES esp_event esp_http_server esp_netif esp_wifi lwip nvs_flash
             esp_hw_support heap zectrix_epd
)

target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)