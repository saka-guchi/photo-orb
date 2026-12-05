idf_component_register(
    SRCS
        "esp_brookesia_app_settings.cpp"
        "assets/icon_settings_112_112.c"
    INCLUDE_DIRS
        "."
    REQUIRES
        brookesia_core
        photo_orb_sys
    WHOLE_ARCHIVE
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
