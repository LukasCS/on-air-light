# ESP-IDF project that builds src/main.cpp for Espressif's QEMU (machine esp32).
# Arduino-ESP32 4.0.0 is used as an ESP-IDF component, the way its idf_component_examples do.
# The three source trees in deps/ are cloned at pinned commits by tools/qemu_run.py (see DEPS there).
cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/deps/arduino ${CMAKE_CURRENT_LIST_DIR}/deps/esp-protocols/components/mdns)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(on_air_light_qemu)

# ESPmDNS (part of the Arduino core) includes mdns.h. With the component manager that header comes
# from espressif/mdns; here the same component is a plain source tree, so link it to the core.
idf_component_get_property(arduino_lib arduino COMPONENT_LIB)
idf_component_get_property(mdns_lib mdns COMPONENT_LIB)
target_link_libraries(${arduino_lib} PUBLIC ${mdns_lib})
