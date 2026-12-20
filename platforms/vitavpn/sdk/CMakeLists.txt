cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND NOT VVPN_HOST_BUILD)
  if(DEFINED ENV{VITASDK})
    file(TO_CMAKE_PATH "$ENV{VITASDK}/share/vita.toolchain.cmake" CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_TOOLCHAIN_FILE}" CACHE PATH "toolchain file")
  endif()
endif()

project(libvitavpn C)

set(CMAKE_C_STANDARD 11)
if(VVPN_HOST_BUILD)
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -Wall -Wextra -Wno-unused-parameter")
else()
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -fno-tree-vectorize -Wall -Wextra -Wno-unused-parameter")
endif()

set(VVPN_PLUGIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../plugin")
set(VVPN_INC_DIRS
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${VVPN_PLUGIN_DIR}"
)

add_library(vitavpn_crypto STATIC
  "${VVPN_PLUGIN_DIR}/wg_core.c"
  "${VVPN_PLUGIN_DIR}/ts_core.c"
  "${VVPN_PLUGIN_DIR}/ts_derp.c"
)
target_include_directories(vitavpn_crypto PUBLIC ${VVPN_INC_DIRS})

add_library(vitavpn_net STATIC
  "${CMAKE_CURRENT_SOURCE_DIR}/src/vitavpn_net.c"
)
target_include_directories(vitavpn_net PUBLIC ${VVPN_INC_DIRS})
target_link_libraries(vitavpn_net PUBLIC vitavpn_crypto)

add_library(vitavpn_provider STATIC
  "${CMAKE_CURRENT_SOURCE_DIR}/src/vitavpn_provider.c"
)
target_include_directories(vitavpn_provider PUBLIC ${VVPN_INC_DIRS})

add_library(vitavpn_i18n STATIC
  "${CMAKE_CURRENT_SOURCE_DIR}/src/vitavpn_i18n.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/vitavpn_errors.c"
)
target_include_directories(vitavpn_i18n PUBLIC ${VVPN_INC_DIRS})

add_library(vitavpn STATIC
  "${VVPN_PLUGIN_DIR}/wg_core.c"
  "${VVPN_PLUGIN_DIR}/ts_core.c"
  "${VVPN_PLUGIN_DIR}/ts_derp.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/vitavpn_net.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/vitavpn_provider.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/vitavpn_i18n.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/vitavpn_errors.c"
)
target_include_directories(vitavpn PUBLIC ${VVPN_INC_DIRS})

if(VVPN_HOST_BUILD)
  add_executable(custom_vpn_template "${CMAKE_CURRENT_SOURCE_DIR}/examples/custom_vpn_template.c")
  target_link_libraries(custom_vpn_template PRIVATE vitavpn)
endif()
