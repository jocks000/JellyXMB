cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    file(TO_CMAKE_PATH "$ENV{VITASDK}/share/vita.toolchain.cmake" CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_TOOLCHAIN_FILE}" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK environment variable.")
  endif()
endif()

project(vitavpn C)
include("${VITASDK}/share/vita.cmake" REQUIRED)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -fno-tree-vectorize -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter -fno-builtin")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -nostdlib -Wl,--gc-sections -Wl,-u,module_start -Wl,-u,module_stop")

add_executable(${PROJECT_NAME}
  vitavpn_plugin.c
  wg_core.c
  ts_core.c
  ts_derp.c
)

target_link_libraries(${PROJECT_NAME}
  taihen_stub_weak
  SceLibKernel_stub
  SceIofilemgr_stub
  SceAppMgr_stub
  SceNet_stub_weak
  SceRtc_stub_weak
)

add_custom_command(
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/vitavpn.suprx"
  COMMAND "${VITA_ELF_CREATE}" -e "${CMAKE_CURRENT_SOURCE_DIR}/exports.yml" "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}" "${CMAKE_CURRENT_BINARY_DIR}/vitavpn.velf"
  COMMAND "${VITA_MAKE_FSELF}" -c -s "${CMAKE_CURRENT_BINARY_DIR}/vitavpn.velf" "${CMAKE_CURRENT_BINARY_DIR}/vitavpn.suprx"
  DEPENDS ${PROJECT_NAME} "${CMAKE_CURRENT_SOURCE_DIR}/exports.yml"
  VERBATIM
)
add_custom_target(vitavpn-suprx ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/vitavpn.suprx")
