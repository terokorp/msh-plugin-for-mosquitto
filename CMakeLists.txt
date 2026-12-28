cmake_minimum_required(VERSION 3.16)
project(mosquitto_msh_plugin VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

find_path(MOSQUITTO_INCLUDE_DIR NAMES mosquitto_plugin.h)
foreach(header mosquitto.h mosquitto_broker.h mosquitto_plugin.h)
    if(NOT EXISTS "${MOSQUITTO_INCLUDE_DIR}/${header}")
        message(FATAL_ERROR "Missing ${header}. Set MOSQUITTO_INCLUDE_DIR to the Mosquitto development headers directory.")
    endif()
endforeach()

find_package(PkgConfig REQUIRED)
pkg_check_modules(PROTOBUF_C REQUIRED IMPORTED_TARGET libprotobuf-c)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(PROTOC protoc)
find_program(PROTOC_C protoc-c)
find_path(PROTOBUF_INCLUDE_DIR google/protobuf/descriptor.proto)
set(PROTO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/protobufs")
if(NOT EXISTS "${PROTO_ROOT}/meshtastic/mqtt.proto")
    message(FATAL_ERROR "Run git submodule update --init protobufs before building")
endif()
if(NOT PROTOC OR NOT PROTOC_C OR NOT PROTOBUF_INCLUDE_DIR)
    message(FATAL_ERROR "Install protobuf-compiler, protobuf-c-compiler and libprotobuf-dev")
endif()

set(GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(DESCRIPTORS "${GENERATED_DIR}/mqtt.pb")
set(PREPARE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/prepare_descriptors.py")
set(SCHEMAS google/protobuf/descriptor)
set(PROTO_FILES "${PROTOBUF_INCLUDE_DIR}/google/protobuf/descriptor.proto")
foreach(schema mqtt mesh channel config device_ui field_metadata module_config portnums telemetry xmodem atak)
    list(APPEND SCHEMAS "meshtastic/${schema}")
    list(APPEND PROTO_FILES "${PROTO_ROOT}/meshtastic/${schema}.proto")
endforeach()
foreach(schema IN LISTS SCHEMAS)
    list(APPEND INPUTS "${schema}.proto")
    list(APPEND BINDINGS "${GENERATED_DIR}/${schema}.pb-c.c"
                         "${GENERATED_DIR}/${schema}.pb-c.h")
endforeach()
add_custom_command(OUTPUT ${BINDINGS}
    BYPRODUCTS "${DESCRIPTORS}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${GENERATED_DIR}"
    COMMAND "${PROTOC}" "-I${PROTO_ROOT}" "-I${PROTOBUF_INCLUDE_DIR}"
            "--descriptor_set_out=${DESCRIPTORS}" --include_imports meshtastic/mqtt.proto
    COMMAND "${Python3_EXECUTABLE}" "${PREPARE}" "${DESCRIPTORS}"
    COMMAND "${PROTOC_C}" "--descriptor_set_in=${DESCRIPTORS}"
            "--c_out=${GENERATED_DIR}" ${INPUTS}
    DEPENDS ${PROTO_FILES} "${PREPARE}"
    VERBATIM)
add_library(meshtastic_proto OBJECT ${BINDINGS})
set_target_properties(meshtastic_proto PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(meshtastic_proto PUBLIC "${GENERATED_DIR}")
target_link_libraries(meshtastic_proto PUBLIC PkgConfig::PROTOBUF_C)

# Mosquitto loads this module and supplies the broker API at runtime.
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
add_library(mosquitto_msh_plugin MODULE src/plugin.c src/hop_limit.c
    src/public_filter.c src/port_filter.c src/position_filter.c)
target_include_directories(mosquitto_msh_plugin PRIVATE "${MOSQUITTO_INCLUDE_DIR}")
target_link_libraries(mosquitto_msh_plugin PRIVATE meshtastic_proto OpenSSL::Crypto)
install(TARGETS mosquitto_msh_plugin LIBRARY DESTINATION lib)

include(CTest)
if(BUILD_TESTING)
    add_executable(test_hop_limit tests/test_hop_limit.c src/hop_limit.c)
    target_include_directories(test_hop_limit PRIVATE src)
    target_link_libraries(test_hop_limit PRIVATE meshtastic_proto)
    add_test(NAME hop_limit_policy COMMAND test_hop_limit)
endif()
