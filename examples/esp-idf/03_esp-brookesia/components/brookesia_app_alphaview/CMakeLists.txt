set(SRCS
    "esp_brookesia_app_alphaview.cpp"
    "ptp/liveview_parser.cpp"
    "ptp/sony_prop_parser.cpp"
    "ptp/ssdp_discovery.cpp"
    "ptp/ptpip_transport.cpp"
    "ptp/sony_ptp_client.cpp"
    "pipeline/liveview_decoder.cpp"
    "pipeline/alphaview_controller.cpp"
    "storage/alphaview_gallery.cpp"
    "ui/alphaview_ui.cpp"
    "assets/icon_alphaview_112_112.c"
)

idf_component_register(
    SRCS ${SRCS}
    INCLUDE_DIRS "."
    REQUIRES
        brookesia_core
        orb_sys
        espressif__esp_new_jpeg
        joltwallet__littlefs
        esp_wifi
        esp_netif
        lwip
        esp_event
        nvs_flash
        esp_timer
        driver
    WHOLE_ARCHIVE
)

set_source_files_properties(
    "esp_brookesia_app_alphaview.cpp"
    "ptp/liveview_parser.cpp"
    "ptp/sony_prop_parser.cpp"
    "ptp/ssdp_discovery.cpp"
    "ptp/ptpip_transport.cpp"
    "ptp/sony_ptp_client.cpp"
    "pipeline/liveview_decoder.cpp"
    "pipeline/alphaview_controller.cpp"
    "storage/alphaview_gallery.cpp"
    "ui/alphaview_ui.cpp"
    PROPERTIES COMPILE_FLAGS "-Wno-missing-field-initializers"
)
