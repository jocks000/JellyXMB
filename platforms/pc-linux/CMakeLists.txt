cmake_minimum_required(VERSION 3.16)
project(JellyXMBPC C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O3 -Wall -Wextra -Wno-unused-parameter")

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)
pkg_check_modules(SDL2_TTF REQUIRED SDL2_ttf)
pkg_check_modules(CURL REQUIRED libcurl)

add_executable(jellyxmb
  src/jellyxmb_pc.c
  ../../third_party/cjson/cJSON.c
)

target_include_directories(jellyxmb PRIVATE
  ../../third_party/cjson
  ../../third_party/stb
  ${SDL2_INCLUDE_DIRS}
  ${SDL2_TTF_INCLUDE_DIRS}
  ${CURL_INCLUDE_DIRS}
)

target_link_libraries(jellyxmb PRIVATE
  ${SDL2_LIBRARIES}
  ${SDL2_TTF_LIBRARIES}
  ${CURL_LIBRARIES}
  m
)
