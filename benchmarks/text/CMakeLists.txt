cmake_minimum_required(VERSION 3.20)
project(WirelessDockTextBench LANGUAGES CXX OBJCXX)
set(capture "${CMAKE_CURRENT_SOURCE_DIR}/../../mac-host/capture")
# Link only the production encoder. No ScreenCaptureKit, window or display manager.
add_executable(wd-text-bench bench.mm "${capture}/encoder.mm")
target_include_directories(wd-text-bench PRIVATE "${capture}")
set_target_properties(wd-text-bench PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED YES)
target_compile_options(wd-text-bench PRIVATE -fobjc-arc -Wall -Wextra)
target_link_libraries(wd-text-bench PRIVATE z "-framework CoreGraphics" "-framework CoreText"
    "-framework CoreMedia" "-framework CoreVideo" "-framework VideoToolbox"
    "-framework ImageIO" "-framework Foundation")
