cmake_minimum_required(VERSION 3.20)

project(PC_Cleaner)

file(STRINGS "${CMAKE_SOURCE_DIR}/VERSION" PC_CLEANER_VERSION LIMIT_COUNT 1)
if(NOT PC_CLEANER_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "VERSION must contain a semantic version such as 1.0.1")
endif()

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(WEBVIEW2_ROOT
    "${CMAKE_SOURCE_DIR}/third_party/WebView2"
)

set(WEBVIEW2_INCLUDE
    "${WEBVIEW2_ROOT}/build/native/include"
)

set(WEBVIEW2_LIB
    "${WEBVIEW2_ROOT}/build/native/x64/WebView2Loader.dll.lib"
)

set(WEBVIEW2_DLL
    "${WEBVIEW2_ROOT}/build/native/x64/WebView2Loader.dll"
)

add_executable(PC_Cleaner WIN32
    src/main.cpp
    src/Cleaner.cpp
    src/Cleaner.h
    src/UpdateManager.cpp
    src/UpdateManager.h
    src/Diagnostics.cpp
    src/Diagnostics.h
)

if(MSVC)
    target_compile_options(PC_Cleaner PRIVATE /utf-8)
endif()

target_compile_definitions(PC_Cleaner PRIVATE
    PC_CLEANER_VERSION="${PC_CLEANER_VERSION}"
    WINVER=0x0A00
    _WIN32_WINNT=0x0A00
)

target_include_directories(PC_Cleaner PRIVATE
    "${WEBVIEW2_INCLUDE}"
    "${CMAKE_SOURCE_DIR}/src"
)

target_link_libraries(PC_Cleaner PRIVATE
    "${WEBVIEW2_LIB}"
    ole32
    oleaut32
    user32
    shlwapi
    shell32
    winhttp
    urlmon
)

add_custom_command(TARGET PC_Cleaner POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/ui"
        "$<TARGET_FILE_DIR:PC_Cleaner>/ui"
)

file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
configure_file("${CMAKE_SOURCE_DIR}/cmake/version.js.in" "${CMAKE_BINARY_DIR}/generated/version.js" @ONLY)

add_custom_command(TARGET PC_Cleaner POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_BINARY_DIR}/generated/version.js"
        "$<TARGET_FILE_DIR:PC_Cleaner>/ui/version.js"
)

add_custom_command(TARGET PC_Cleaner POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${WEBVIEW2_DLL}"
        "$<TARGET_FILE_DIR:PC_Cleaner>/WebView2Loader.dll"
)

include(CTest)

if(BUILD_TESTING)
    add_executable(CleanupSafetyTests
        tests/CleanupSafetyTests.cpp
    )
    target_include_directories(CleanupSafetyTests PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
    )
    add_test(NAME CleanupSafetyTests COMMAND CleanupSafetyTests)
endif()
