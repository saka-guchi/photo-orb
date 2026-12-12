idf_component_register(
    SRCS
        "orb_sys.cpp"
        "axp2101_monitor.cpp"
        "qmi8658_imu.cpp"
        "wifi_sta.cpp"
        "time_sync.cpp"
        "assets/orb_font_hero_68.c"
        "assets/orb_font_icons_22.c"
        "assets/orb_font_icons_16.c"
        "assets/orb_font_jp_12.c"
        "assets/orb_font_jp_16.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        brookesia_core
        waveshare__esp32_s3_touch_amoled_1_75c
        driver
        nvs_flash
        esp_timer
        esp_wifi
        esp_netif
        esp_event
        esp_pm
        lwip
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
