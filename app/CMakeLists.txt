# mc360 - ReXGlue Recompiled Project
#
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
project(mc360 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Keep build-machine paths (they contain the user name) out of the binaries:
# source file names end up in log and assert messages.
add_compile_options("-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}=mcx360")
# Point REXGLUE_SDK_SOURCE_DIR at the SDK checkout to strip its path too.
set(REXGLUE_SDK_SOURCE_DIR "$ENV{REXGLUE_SDK_DIR}" CACHE PATH "ReXGlue SDK source checkout")
if(REXGLUE_SDK_SOURCE_DIR)
    add_compile_options("-ffile-prefix-map=${REXGLUE_SDK_SOURCE_DIR}=rexglue-sdk")
endif()

include(generated/rexglue.cmake)

# The SDK install ships sources the game compiles (rex_app.cpp): strip that
# folder from the binaries too.
if(rexglue_DIR)
    get_filename_component(MC360_REXGLUE_PREFIX "${rexglue_DIR}/../../.." ABSOLUTE)
    add_compile_options("-ffile-prefix-map=${MC360_REXGLUE_PREFIX}=rexglue-install")
endif()

# Sources
set(MC360_SOURCES
    src/main.cpp
)

if(WIN32)
    # App icon (Explorer, taskbar, window): same artwork as iOS/Mac/Android.
    enable_language(RC)
    add_executable(mc360 WIN32 ${MC360_SOURCES} platform/windows/mc360.rc)
    # The same name as the iOS and Mac apps.
    set_target_properties(mc360 PROPERTIES OUTPUT_NAME "MCX360 Edition")
    target_link_libraries(mc360 PRIVATE dbghelp)
    # Symbol map of each build, to read crash addresses from players' logs.
    target_link_options(mc360 PRIVATE "LINKER:/map:${CMAKE_BINARY_DIR}/mc360.map")
elseif(ANDROID)
    # There is no process entry point to own on Android: SDLActivity loads a
    # shared library and calls SDL_main through it. The library must be named
    # libmain.so, which is what SDLActivity's default getLibraries() loads.
    add_library(mc360 SHARED ${MC360_SOURCES})
    set_target_properties(mc360 PROPERTIES OUTPUT_NAME main)
    # Every recompiled guest call (20,000 functions) went through the PLT, which
    # cost up to a fifth of a busy guest thread's time.
    target_link_options(mc360 PRIVATE -Wl,-Bsymbolic-functions)
else()
    add_executable(mc360 ${MC360_SOURCES})
endif()

# mc360_register.cpp is a flat table of ~54k function-pointer registrations with
# no control flow worth optimising, but -O3 spends >10 minutes on it -- it was the
# single long pole in every build. -O1 produces the same table in seconds.
set_source_files_properties(
    ${CMAKE_CURRENT_SOURCE_DIR}/generated/default/mc360_register.cpp
    PROPERTIES COMPILE_OPTIONS "-O1")

rexglue_setup_target(mc360)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # Produce a .app rather than a bare executable.
    set_target_properties(mc360 PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/platform/ios/Info.plist"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.devz.mc360"
        # The SDK's helper sets @executable_path, which is right for a flat macOS
        # layout; inside a bundle the dylibs live in Frameworks/.
        INSTALL_RPATH "@executable_path/Frameworks"
        BUILD_WITH_INSTALL_RPATH ON
    )

    # Everything the app dlopens or links must ship inside the bundle and be
    # signed with it: iOS will not load a dylib from outside the app.
    set(MC360_IOS_SDK "${REXGLUE_SDK_SOURCE_DIR}/out/ios-arm64/Release" CACHE PATH
        "Folder with the iOS SDK build's dylibs")
    set(MC360_IOS_EMBED
        "${MC360_IOS_SDK}/librexruntime.dylib"
        "${MC360_IOS_SDK}/librexgpu-xenos.dylib"
        "${MC360_IOS_SDK}/libMoltenVK.dylib"
    )
    add_custom_command(TARGET mc360 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_BUNDLE_CONTENT_DIR:mc360>/Frameworks"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${MC360_IOS_EMBED}
            "$<TARGET_BUNDLE_CONTENT_DIR:mc360>/Frameworks"
        COMMENT "Embedding runtime dylibs into mc360.app/Frameworks"
        VERBATIM
    )

    # App icons. Without an asset catalog iOS resolves icons by filename from
    # the bundle root, driven by CFBundleIcons in Info.plist, so the PNGs go in
    # flat rather than into a Resources/ subdirectory.
    file(GLOB MC360_IOS_ICONS "${CMAKE_CURRENT_SOURCE_DIR}/platform/ios/icons/*.png")
    add_custom_command(TARGET mc360 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${MC360_IOS_ICONS}
            "$<TARGET_BUNDLE_CONTENT_DIR:mc360>"
        COMMENT "Copying app icons into mc360.app"
        VERBATIM
    )
endif()
