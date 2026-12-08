set(SRCS
    "esp_brookesia_app_photo.cpp"
    "storage/jpeg_header_check.cpp"
    "storage/exif_parser.cpp"
    "storage/photo_store.cpp"
    "decoder/photo_decoder.cpp"
    "transfer/auth_session.cpp"
    "transfer/transfer_server.cpp"
    "transfer/google_photos_sync.cpp"
    "ui/photo_ui.cpp"
    "assets/icon_photo_112_112.c"
)

idf_component_register(
    SRCS ${SRCS}
    INCLUDE_DIRS "."
    REQUIRES
        brookesia_core
        orb_sys
        espressif__esp_new_jpeg
        espressif__cjson
        joltwallet__littlefs
        esp_wifi
        esp_http_server
        esp_http_client
        mbedtls
        esp_netif
        lwip
        esp_event
        nvs_flash
        esp_timer
    EMBED_FILES
        "assets/uploader.html.gz"
    WHOLE_ARCHIVE
)

set_source_files_properties(
    "esp_brookesia_app_photo.cpp"
    "storage/jpeg_header_check.cpp"
    "storage/exif_parser.cpp"
    "storage/photo_store.cpp"
    "decoder/photo_decoder.cpp"
    "transfer/auth_session.cpp"
    "transfer/transfer_server.cpp"
    "transfer/google_photos_sync.cpp"
    "ui/photo_ui.cpp"
    PROPERTIES COMPILE_FLAGS "-Wno-missing-field-initializers"
)
