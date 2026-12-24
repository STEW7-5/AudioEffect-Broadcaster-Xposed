cmake_minimum_required(VERSION 3.22.1)
project(voiceforge_dsp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(NATIVE_SHARED_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../../../native)

add_library(voiceforge_dsp SHARED
    ${NATIVE_SHARED_DIR}/dsp_engine.cpp
    jni_bridge.cpp
)

target_include_directories(voiceforge_dsp PRIVATE
    ${NATIVE_SHARED_DIR}
)

target_compile_options(voiceforge_dsp PRIVATE
    -fvisibility=hidden
    -fvisibility-inlines-hidden
)

# Mandatory 16 KB ELF page alignment + full RELRO for Android 15/16+ (API 35/36)
target_link_options(voiceforge_dsp PRIVATE
    -Wl,--exclude-libs,ALL
    -Wl,-z,max-page-size=16384
    -Wl,-z,relro,-z,now
)

target_link_libraries(voiceforge_dsp
    log
)
