cmake_minimum_required(VERSION 3.22.1)
project(voiceforge_zygisk LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(NATIVE_SHARED_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../native)

add_library(voiceforge_zygisk SHARED
    ${NATIVE_SHARED_DIR}/dsp_engine.cpp
    src/plt_hook.cpp
    src/main.cpp
)

target_include_directories(voiceforge_zygisk PRIVATE
    ${NATIVE_SHARED_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

# Do NOT use -ffast-math: it compiles out std::isfinite() NaN/Inf guards!
target_compile_options(voiceforge_zygisk PRIVATE
    -O3
    -fno-math-errno
    -fno-trapping-math
    -fvisibility=hidden
    -fvisibility-inlines-hidden
    -Wall
)

if(ANDROID_ABI STREQUAL "arm64-v8a")
    target_compile_options(voiceforge_zygisk PRIVATE -mbranch-protection=standard)
endif()

# Mandatory 16 KB ELF page alignment + full RELRO + NX stack for Android 15/16+ (API 35/36)
target_link_options(voiceforge_zygisk PRIVATE
    -Wl,--exclude-libs,ALL
    -Wl,-z,max-page-size=16384
    -Wl,-z,common-page-size=16384
    -Wl,-z,relro,-z,now
    -Wl,-z,noexecstack
)

target_link_libraries(voiceforge_zygisk
    log
    dl
    OpenSLES
)
