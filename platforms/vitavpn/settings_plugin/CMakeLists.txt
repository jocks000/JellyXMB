cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    file(TO_CMAKE_PATH "$ENV{VITASDK}/share/vita.toolchain.cmake" CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_TOOLCHAIN_FILE}" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK environment variable.")
  endif()
endif()

project(vitavpn_settings C)
include("${VITASDK}/share/vita.cmake" REQUIRED)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wl,-q -O2 -fno-tree-vectorize -Wall -Wextra -Wno-unused-parameter -fno-builtin")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -nostdlib")

add_executable(${PROJECT_NAME}
  vitavpn_settings.c
)

target_link_libraries(${PROJECT_NAME}
  taihen_stub_weak
  SceLibKernel_stub_weak
  SceIofilemgr_stub_weak
  SceKernelThreadMgr_stub_weak
  SceAppMgr_stub_weak
)

set(VSELF_OUT "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.suprx")
set(VELF_OUT  "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.velf")

add_custom_command(
  OUTPUT "${VELF_OUT}"
  COMMAND "${VITA_ELF_CREATE}" -e "${CMAKE_CURRENT_SOURCE_DIR}/exports.yml" "$<TARGET_FILE:${PROJECT_NAME}>" "${VELF_OUT}"
  DEPENDS ${PROJECT_NAME} "${CMAKE_CURRENT_SOURCE_DIR}/exports.yml"
  VERBATIM
)

add_custom_command(
  OUTPUT "${VSELF_OUT}"
  COMMAND "${VITA_MAKE_FSELF}" -c "${VELF_OUT}" "${VSELF_OUT}"
  DEPENDS "${VELF_OUT}"
  VERBATIM
)

add_custom_target(${PROJECT_NAME}_suprx ALL DEPENDS "${VSELF_OUT}")
