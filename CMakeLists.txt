cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    file(TO_CMAKE_PATH "$ENV{VITASDK}/share/vita.toolchain.cmake" CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_TOOLCHAIN_FILE}" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK environment variable to point to your VitaSDK installation.")
  endif()
endif()

project(JellyXMB C)
include("${VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "JellyXMB")
set(VITA_TITLEID  "VFIN00001")
set(VITA_VERSION  "01.00")

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -fno-tree-vectorize -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--gc-sections")

add_executable(${PROJECT_NAME}
  src/main.c
  src/bg.c
  src/boot.c
  src/config.c
  src/i18n.c
  src/assets.c
  src/audio.c
  src/jellyfin.c
  src/music_player.c
  src/fmp4_remux.c
  src/player.c
  src/xmb.c
  third_party/cjson/cJSON.c
  platforms/vitavpn/sdk/src/vitavpn_i18n.c
  platforms/vitavpn/sdk/src/vitavpn_errors.c
)

set_source_files_properties(src/fmp4_remux.c src/player.c third_party/cjson/cJSON.c PROPERTIES COMPILE_FLAGS "-Os -fno-tree-vectorize")
target_include_directories(${PROJECT_NAME} PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/cjson
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb
  ${CMAKE_CURRENT_SOURCE_DIR}/platforms/vitavpn/sdk/include
)

target_link_libraries(${PROJECT_NAME}
  vita2d
  curl
  mbedtls
  mbedx509
  mbedcrypto
  pthread
  zstd
  freetype
  png
  jpeg
  bz2
  z
  m
  SceDisplay_stub
  SceGxm_stub
  SceAppMgr_stub
  SceCtrl_stub
  SceAudio_stub
  SceAvPlayer_stub_weak
  SceNet_stub_weak
  SceNetCtl_stub_weak
  SceSysmodule_stub
  SceCommonDialog_stub
  SceAppUtil_stub
  ScePower_stub
  ScePgf_stub_weak
  ScePvf_stub_weak
)

vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME} STRIPPED)

file(GLOB_RECURSE JELLYXMB_ASSETS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
  "assets/icons/*.png"
  "assets/visualizers/*.png"
  "assets/sounds/*.wav"
  "assets/fonts/*.ttf"
  "sce_sys/*.png"
  "sce_sys/*.xml"
)

set(VPK_ASSET_ARGS "")
set(VPK_ASSET_DEPS "")
foreach(ASSET_REL ${JELLYXMB_ASSETS})
  list(APPEND VPK_ASSET_ARGS "-a" "${CMAKE_CURRENT_SOURCE_DIR}/${ASSET_REL}=${ASSET_REL}")
  list(APPEND VPK_ASSET_DEPS "${CMAKE_CURRENT_SOURCE_DIR}/${ASSET_REL}")
endforeach()

set(VPK_SFO "${CMAKE_CURRENT_BINARY_DIR}/param.sfo")
set(VPK_OUT "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.vpk")

add_custom_command(
  OUTPUT "${VPK_SFO}"
  COMMAND "${VITA_MKSFOEX}" -s "APP_VER=${VITA_VERSION}" -s "TITLE_ID=${VITA_TITLEID}" "${VITA_APP_NAME}" "${VPK_SFO}"
  DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.self"
  COMMENT "Generating param.sfo for ${PROJECT_NAME}.vpk"
  VERBATIM
)

add_custom_command(
  OUTPUT "${VPK_OUT}"
  COMMAND "${VITA_PACK_VPK}" -s "${VPK_SFO}" -b "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.self" ${VPK_ASSET_ARGS} "${VPK_OUT}"
  DEPENDS "${VPK_SFO}" "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.self" ${VPK_ASSET_DEPS}
  COMMENT "Building VPK ${PROJECT_NAME}.vpk"
  VERBATIM
)

add_custom_target(${PROJECT_NAME}-vpk ALL DEPENDS "${VPK_OUT}")
