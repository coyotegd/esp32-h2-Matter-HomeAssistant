idf_component_register(SRCS             "app_driver.cpp"
                       INCLUDE_DIRS      "include"
                       PRIV_INCLUDE_DIRS "${ESP_MATTER_PATH}/examples/common/utils"
                       REQUIRES          esp_matter device led_driver iot_button log)

target_compile_options(${COMPONENT_LIB} PRIVATE "-DCHIP_HAVE_CONFIG_H")
