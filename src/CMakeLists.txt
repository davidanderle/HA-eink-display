FILE(GLOB_RECURSE app_sources ${CMAKE_SOURCE_DIR}/src/*.c)

# Only these, and what they depend on, are built (see MINIMAL_BUILD)
idf_component_register(SRCS ${app_sources}
                       PRIV_REQUIRES bt mbedtls esp_adc esp_driver_gpio esp_driver_spi
                                     esp_pm esp_psram esp_timer nvs_flash spiffs)

# See tools/optimise.py for the libraries
target_compile_options(${COMPONENT_LIB} PRIVATE -O3)
