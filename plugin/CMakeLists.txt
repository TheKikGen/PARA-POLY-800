# PARA/POLY-800 plugins: CLAP first, VST3 (and AUv2 on macOS) through clap-wrapper (MIT). Two plugins from one source:
#   PARA-POLY-800   (PARA_PURE=1: the Poly-800 only)   and   PARA-POLY-800EX (extensions).
#   macOS:   cmake -S plugin -B plugin/build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build plugin/build
#   Windows: cmake -S plugin -B plugin/build -G "Visual Studio 17 2022" -A x64 && cmake --build plugin/build --config Release
#            (then plugin/make_zip_win.ps1)
cmake_minimum_required(VERSION 3.21)
set(CMAKE_OSX_DEPLOYMENT_TARGET 11.0 CACHE STRING "")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # static runtime: no VC++ redistributable needed
if(APPLE)
    project(parapoly800 VERSION 0.0.6 LANGUAGES C CXX OBJC OBJCXX)
else()
    project(parapoly800 VERSION 0.0.6 LANGUAGES C CXX)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    add_compile_options(/utf-8 /MP)
    add_compile_definitions(_USE_MATH_DEFINES NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

add_subdirectory(third_party/clap)
set(CLAP_WRAPPER_DOWNLOAD_DEPENDENCIES TRUE CACHE BOOL "")
set(CLAP_WRAPPER_DONT_ADD_TARGETS FALSE CACHE BOOL "")
add_subdirectory(third_party/clap-wrapper)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(CORE_SOURCES ${ROOT}/core/para_core.cpp src/para_clap.cpp)
# a new instance starts on the first factory preset: keep core/default_preset.h equal to PRESETS_NATIVE[0]
execute_process(COMMAND ${CMAKE_COMMAND} -DPRESETS=${ROOT}/ui/presets_native.js -DHEADER=${ROOT}/core/default_preset.h
                        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_default_preset.cmake COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ROOT}/core/default_preset.h)

if(WIN32)
    set(WEBVIEW2_VERSION "1.0.2903.40" CACHE STRING "Microsoft.Web.WebView2 NuGet package version")
    set(WEBVIEW2_DIR "" CACHE PATH "unpacked Microsoft.Web.WebView2 package (contains build/native)")
    if(NOT WEBVIEW2_DIR)
        include(FetchContent)
        FetchContent_Declare(webview2 URL https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/${WEBVIEW2_VERSION}
                             DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        FetchContent_MakeAvailable(webview2)
        set(WEBVIEW2_DIR ${webview2_SOURCE_DIR})
    endif()
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|arm64")
        set(WV2_ARCH arm64)
    else()
        set(WV2_ARCH x64)
    endif()
elseif(NOT APPLE)
    message(FATAL_ERROR "PARA/POLY-800 builds on macOS and Windows (the panel needs WKWebView or WebView2)")
endif()

# one plugin per variant
function(para_plugin TARGET OUTNAME PURE AUSUB)
    set(RES ${CMAKE_BINARY_DIR}/resources_${TARGET})
    file(MAKE_DIRECTORY ${RES})
    if(PURE)
        set(PUREJS true)
    else()
        set(PUREJS false)
    endif()
    # the single-file panel (banks, variant and font inlined), the licences
    execute_process(COMMAND ${CMAKE_COMMAND} -DPANEL=${ROOT}/ui/panel.html -DPRESETS=${ROOT}/ui/presets_native.js
                            -DFONT=${ROOT}/ui/fonts/DSEG14Classic-Regular.woff2 -DPURE=${PUREJS} -DOUT=${RES}/ui.html
                            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/make_ui.cmake COMMAND_ERROR_IS_FATAL ANY)
    configure_file(${ROOT}/LICENSE ${RES}/LICENSE.txt COPYONLY)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/resources/THIRD_PARTY_LICENSES.txt ${RES}/THIRD_PARTY_LICENSES.txt COPYONLY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                 ${ROOT}/ui/panel.html ${ROOT}/ui/presets_native.js
                 ${ROOT}/ui/fonts/DSEG14Classic-Regular.woff2 ${CMAKE_CURRENT_SOURCE_DIR}/cmake/make_ui.cmake)

    option(PARA_COPY_AFTER_BUILD "Install built macOS bundles into ~/Library/Audio/Plug-Ins" ON)
    if(APPLE)
        add_library(${TARGET}-impl STATIC ${CORE_SOURCES} ${ROOT}/core/platform_mac.mm src/gui_mac.mm)
        target_link_libraries(${TARGET}-impl PUBLIC clap "-framework Cocoa" "-framework WebKit" "-framework UniformTypeIdentifiers" "-framework AudioToolbox")
        target_compile_options(${TARGET}-impl PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc> $<$<NOT:$<CONFIG:Debug>>:-O2>)
        set(FORMATS CLAP VST3 AUV2)
        set(COPY ${PARA_COPY_AFTER_BUILD})
    else()
        set(EMBED_CPP ${CMAKE_BINARY_DIR}/generated_${TARGET}/para_embedded.cpp)
        add_custom_command(OUTPUT ${EMBED_CPP}
            COMMAND ${CMAKE_COMMAND} -DUI=${RES}/ui.html -DOUT=${EMBED_CPP} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
            DEPENDS ${RES}/ui.html ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake COMMENT "${OUTNAME}: embedding the panel")
        add_library(${TARGET}-impl STATIC ${CORE_SOURCES} ${ROOT}/core/platform_win.cpp src/gui_win.cpp ${EMBED_CPP})
        target_include_directories(${TARGET}-impl PRIVATE src ${WEBVIEW2_DIR}/build/native/include)
        target_link_libraries(${TARGET}-impl PUBLIC clap ${WEBVIEW2_DIR}/build/native/${WV2_ARCH}/WebView2LoaderStatic.lib
                              user32 ole32 oleaut32 uuid shell32 comdlg32 advapi32 version)
        target_compile_options(${TARGET}-impl PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/O2 /W3>)
        set(FORMATS CLAP VST3)
        set(COPY FALSE)   # Program Files\Common Files needs admin rights: copy by hand / with the installer
    endif()
    target_include_directories(${TARGET}-impl PRIVATE ${ROOT}/core ${ROOT}/engine)
    string(REPLACE "." "_" PARA_VERSION_ID "${PROJECT_VERSION}")
    target_compile_definitions(${TARGET}-impl PRIVATE PARA_PURE=${PURE} PARA_VERSION="${PROJECT_VERSION}" PARA_VERSION_ID=${PARA_VERSION_ID})

    make_clapfirst_plugins(
        TARGET_NAME ${TARGET}
        IMPL_TARGET ${TARGET}-impl
        OUTPUT_NAME "${OUTNAME}"
        ENTRY_SOURCE src/para_entry.cpp
        BUNDLE_IDENTIFIER "com.mtzvfilm.${TARGET}"
        BUNDLE_VERSION ${PROJECT_VERSION}
        COPY_AFTER_BUILD ${COPY}
        PLUGIN_FORMATS ${FORMATS}
        WINDOWS_FOLDER_VST3 TRUE
        RESOURCE_DIRECTORY ${RES}
        ASSET_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/out
        AUV2_MANUFACTURER_NAME "mtzvfilm"
        AUV2_MANUFACTURER_CODE "Mtzv"
        AUV2_SUBTYPE_CODE "${AUSUB}"
        AUV2_INSTRUMENT_TYPE "aumu"
    )
    if(APPLE)   # the panel / licences into every bundle (built and installed copies) on EVERY build: a panel change needs no relink
        set(RES_CMDS
            COMMAND ${CMAKE_COMMAND} -E copy_directory ${RES} ${CMAKE_BINARY_DIR}/out/${OUTNAME}.clap/Contents/Resources
            COMMAND ${CMAKE_COMMAND} -E copy_directory ${RES} ${CMAKE_BINARY_DIR}/out/${OUTNAME}.vst3/Contents/Resources
            COMMAND ${CMAKE_COMMAND} -E copy_directory ${RES} ${CMAKE_BINARY_DIR}/out/${OUTNAME}.component/Contents/Resources)
        if(PARA_COPY_AFTER_BUILD)
            set(PI $ENV{HOME}/Library/Audio/Plug-Ins)
            list(APPEND RES_CMDS
                COMMAND ${CMAKE_COMMAND} -E copy_directory ${RES} ${PI}/CLAP/${OUTNAME}.clap/Contents/Resources
                COMMAND ${CMAKE_COMMAND} -E copy_directory ${RES} ${PI}/VST3/${OUTNAME}.vst3/Contents/Resources
                COMMAND ${CMAKE_COMMAND} -E copy_directory ${RES} ${PI}/Components/${OUTNAME}.component/Contents/Resources)
        endif()
        # The linker signs only the executable; the resources added above leave the bundle without a sealed signature,
        # which hosts may refuse to load. Sign every bundle ad hoc afterwards, as make_pkg.sh does for the installer.
        set(BUNDLES ${CMAKE_BINARY_DIR}/out/${OUTNAME}.clap ${CMAKE_BINARY_DIR}/out/${OUTNAME}.vst3
                    ${CMAKE_BINARY_DIR}/out/${OUTNAME}.component)
        if(PARA_COPY_AFTER_BUILD)
            list(APPEND BUNDLES ${PI}/CLAP/${OUTNAME}.clap ${PI}/VST3/${OUTNAME}.vst3 ${PI}/Components/${OUTNAME}.component)
        endif()
        foreach(bundle IN LISTS BUNDLES)
            list(APPEND RES_CMDS COMMAND codesign --force --sign - ${bundle})
        endforeach()
        add_custom_target(${TARGET}_resources ALL ${RES_CMDS} COMMENT "${OUTNAME}: panel and licences into the bundles, ad-hoc signature")
        add_dependencies(${TARGET}_resources ${TARGET}_clap ${TARGET}_vst3 ${TARGET}_auv2)
    endif()
endfunction()

para_plugin(parapoly800   "PARA-POLY-800"   1 "Pp80")
para_plugin(parapoly800ex "PARA-POLY-800EX" 0 "Pp8x")
