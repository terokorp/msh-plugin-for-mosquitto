cmake_minimum_required(VERSION 3.16)

project(meshtastic_mosquitto_plugin VERSION 0.1.0 LANGUAGES C)

find_path(MOSQUITTO_INCLUDE_DIR
    NAMES mosquitto_plugin.h
)

if(NOT MOSQUITTO_INCLUDE_DIR)
    message(FATAL_ERROR "mosquitto_plugin.h not found. Install the Mosquitto development headers.")
endif()

add_library(meshtastic_mosquitto_plugin SHARED
    src/plugin.c
)

target_include_directories(meshtastic_mosquitto_plugin PRIVATE
    "${MOSQUITTO_INCLUDE_DIR}"
)

set_target_properties(meshtastic_mosquitto_plugin PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
)

install(TARGETS meshtastic_mosquitto_plugin
    LIBRARY DESTINATION lib
    RUNTIME DESTINATION bin
    ARCHIVE DESTINATION lib
)
