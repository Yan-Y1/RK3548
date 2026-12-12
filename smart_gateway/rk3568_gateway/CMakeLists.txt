cmake_minimum_required(VERSION 3.10)
project(rk3568_smart_gateway C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -Wextra -O2 -D_GNU_SOURCE")

find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED gstreamer-1.0 gstreamer-app-1.0)
pkg_check_modules(SQLITE3 REQUIRED sqlite3)

include_directories(
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/third_party
    ${GST_INCLUDE_DIRS}
    ${SQLITE3_INCLUDE_DIRS}
)

add_executable(rk3568_gateway
    src/main.c
    src/logger.c
    src/config_yaml.c
    src/db_sqlite.c
    src/zigbee_uart.c
    src/mqtt_client.c
    src/video_gst.c
    src/qt_server.c
    src/http_server.c
    third_party/mongoose.c
    third_party/cJSON.c
)

target_link_libraries(rk3568_gateway
    ${GST_LIBRARIES}
    ${SQLITE3_LIBRARIES}
    pthread
    m
)
