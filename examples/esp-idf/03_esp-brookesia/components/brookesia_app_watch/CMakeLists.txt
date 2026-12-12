set(SRCS
    "esp_brookesia_app_watch.cpp"
    "ui/watch_ui.cpp"
    "assets/watch_sprites.c"
    "assets/icon_watch_112_112.c"
)

idf_component_register(
    SRCS ${SRCS}
    INCLUDE_DIRS "." "assets"
    REQUIRES
        brookesia_core
        orb_sys
        espressif__esp_new_jpeg
        esp_timer
    EMBED_FILES
        "assets/watch_dial_front.jpg"
        "assets/watch_movement_back.jpg"
    WHOLE_ARCHIVE
)

set_source_files_properties(
    "esp_brookesia_app_watch.cpp"
    "ui/watch_ui.cpp"
    PROPERTIES COMPILE_FLAGS "-Wno-missing-field-initializers"
)
