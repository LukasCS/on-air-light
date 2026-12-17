# The firmware sources are the ones the PlatformIO build uses; nothing is copied.
set(root ${CMAKE_CURRENT_LIST_DIR}/../..)
file(GLOB core_srcs ${root}/lib/lamp_core/src/*.cpp)
idf_component_register(
  SRCS ${root}/src/main.cpp ${root}/src/qemu_board.cpp ${core_srcs}
       ${CMAKE_CURRENT_LIST_DIR}/../deps/neopixel/Adafruit_NeoPixel.cpp
       ${CMAKE_CURRENT_LIST_DIR}/../deps/neopixel/esp.c
  INCLUDE_DIRS ${root}/src ${root}/lib/lamp_core/src ${CMAKE_CURRENT_LIST_DIR}/../deps/neopixel
  REQUIRES arduino mdns esp_eth esp_netif esp_driver_gpio esp_driver_rmt esp_wifi)
# idf.py -DLAMP_BOARD=1 build compiles the same files without LAMP_QEMU (the Wi-Fi and LED code a board
# runs), with the same Arduino core: a compile check only, since QEMU cannot run that path.
if(NOT LAMP_BOARD)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE LAMP_QEMU=1)
endif()
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17>)
