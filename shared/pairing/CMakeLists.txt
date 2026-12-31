# SPDX-License-Identifier: GPL-3.0-only
cmake_minimum_required(VERSION 3.21)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(WirelessDockPairing LANGUAGES C CXX)
    include(CTest)
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Network)
find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)

set(wd_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(NOT TARGET moonlight-common-c)
    set(BUILD_SHARED_LIBS OFF)
    add_subdirectory("${wd_root}/third_party/moonlight-common-c" moonlight-common)
endif()

set(sunshine_src "${wd_root}/third_party/sunshine/src")
add_library(wd_pairing STATIC
    include/wd/pairing.hpp
    client.cpp
    identity.cpp
    "${sunshine_src}/crypto.cpp"
    "${sunshine_src}/dock/pairing/server.cpp")
target_compile_features(wd_pairing PUBLIC cxx_std_17 PRIVATE cxx_std_20)
target_include_directories(wd_pairing PUBLIC include PRIVATE .)
# Qt on Homebrew also adds the entire brew prefix (which may expose a different OpenSSL major).
target_include_directories(wd_pairing SYSTEM BEFORE PRIVATE "${OPENSSL_INCLUDE_DIR}")
target_link_libraries(wd_pairing
    PUBLIC Qt6::Core Qt6::Network
    PRIVATE moonlight-common-c OpenSSL::Crypto)
if(APPLE)
    target_link_libraries(wd_pairing PRIVATE "-framework Security" "-framework CoreFoundation")
elseif(WIN32)
    target_link_libraries(wd_pairing PRIVATE crypt32)
endif()

if(BUILD_TESTING)
    add_executable(wd_pairing_test test.cpp)
    target_link_libraries(wd_pairing_test PRIVATE wd_pairing)
    add_test(NAME wd_pairing_test COMMAND wd_pairing_test)
endif()
