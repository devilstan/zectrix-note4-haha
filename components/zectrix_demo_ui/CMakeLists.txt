idf_component_register(
    SRCS "zectrix_canvas.cc" "zectrix_demo_ui.cc"
    INCLUDE_DIRS "." "include" "font"
    REQUIRES zectrix_board zectrix_epd zectrix_self_test esp_timer
    PRIV_REQUIRES espressif__qrcode
)

idf_component_get_property(qrcode_dir espressif__qrcode COMPONENT_DIR)
target_include_directories(${COMPONENT_LIB} PRIVATE "${qrcode_dir}")
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
