cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    file(TO_CMAKE_PATH "$ENV{VITASDK}/share/vita.toolchain.cmake" CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_TOOLCHAIN_FILE}" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK environment variable.")
  endif()
endif()

project(VitaVPN C)
include("${VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "VitaVPN")
set(VITA_TITLEID  "VVPN00001")
set(VITA_VERSION  "01.30")

set(ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../..")

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -fno-tree-vectorize -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--gc-sections")

add_executable(${PROJECT_NAME}
  main_vpn.c
  "${ROOT_DIR}/third_party/qrcodegen/qrcodegen.c"
  "${ROOT_DIR}/third_party/cjson/cJSON.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/../plugin/wg_core.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/../plugin/ts_core.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/../plugin/ts_derp.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/../sdk/src/vitavpn_i18n.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/../sdk/src/vitavpn_errors.c"
)

target_include_directories(${PROJECT_NAME} PRIVATE
  "${ROOT_DIR}/third_party/qrcodegen"
  "${ROOT_DIR}/third_party/cjson"
  "${CMAKE_CURRENT_SOURCE_DIR}/../plugin"
  "${CMAKE_CURRENT_SOURCE_DIR}/../sdk/include"
)

target_link_libraries(${PROJECT_NAME}
  vita2d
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
  SceNet_stub_weak
  SceNetCtl_stub_weak
  SceSysmodule_stub
  SceCommonDialog_stub
  SceAppUtil_stub
  ScePower_stub
  SceRtc_stub
  ScePgf_stub_weak
  ScePvf_stub_weak
)

vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME} UNSAFE STRIPPED)

set(VPK_SFO "${CMAKE_CURRENT_BINARY_DIR}/param.sfo")
set(VPK_OUT "${CMAKE_CURRENT_BINARY_DIR}/VitaVPN-Installer.vpk")

add_custom_command(
  OUTPUT "${VPK_SFO}"
  COMMAND "${VITA_MKSFOEX}" -s "APP_VER=${VITA_VERSION}" -s "TITLE_ID=${VITA_TITLEID}" "${VITA_APP_NAME}" "${VPK_SFO}"
  DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.self"
  VERBATIM
)

add_custom_command(
  OUTPUT "${VPK_OUT}"
  COMMAND "${VITA_PACK_VPK}" -s "${VPK_SFO}" -b "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.self"
    -a "${CMAKE_CURRENT_SOURCE_DIR}/../plugin/build/vitavpn.suprx=plugin/vitavpn.suprx"
    -a "${CMAKE_CURRENT_SOURCE_DIR}/../settings_plugin/build/vitavpn_settings.suprx=plugin/vitavpn_settings.suprx"
    -a "${ROOT_DIR}/assets/fonts/xmb_regular.ttf=assets/fonts/xmb_regular.ttf"
    -a "${ROOT_DIR}/assets/fonts/xmb_bold.ttf=assets/fonts/xmb_bold.ttf"
    -a "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/icon0.png=sce_sys/icon0.png"
    -a "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/bg.png=sce_sys/livearea/contents/bg.png"
    -a "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/startup.png=sce_sys/livearea/contents/startup.png"
    -a "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/template.xml=sce_sys/livearea/contents/template.xml"
    "${VPK_OUT}"
  DEPENDS "${VPK_SFO}" "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.self" "${CMAKE_CURRENT_SOURCE_DIR}/../plugin/build/vitavpn.suprx" "${CMAKE_CURRENT_SOURCE_DIR}/../settings_plugin/build/vitavpn_settings.suprx"
  VERBATIM
)

add_custom_target(VitaVPN-vpk ALL DEPENDS "${VPK_OUT}")
