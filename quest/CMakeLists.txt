cmake_minimum_required(VERSION 3.22)
project(REDRIVER_VR_ENHANCED LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
include(../cmake/EnhancedGame.cmake)
set(CMAKE_DISABLE_FIND_PACKAGE_PkgConfig TRUE) # Exclude desktop audio drivers from the Android build.
set(SDL_STATIC OFF CACHE BOOL "")
set(SDL_TEST OFF CACHE BOOL "")
add_subdirectory(${dep}/SDL SDL)
set(ALSOFT_UTILS OFF CACHE BOOL "")
set(ALSOFT_EXAMPLES OFF CACHE BOOL "")
set(ALSOFT_INSTALL OFF CACHE BOOL "")
add_subdirectory(${dep}/openal openal)

# Disc movies and the original helicopter sample use the game's PSX codecs.
include(ExternalProject)
find_program(FFMPEG_MAKE NAMES gmake make REQUIRED)
get_filename_component(ndk_bin "${CMAKE_C_COMPILER}" DIRECTORY)
string(REGEX REPLACE "^android-" "" fmv_api "${ANDROID_PLATFORM}")
set(fmv_install "${CMAKE_CURRENT_BINARY_DIR}/fmv")
set(fmv_libraries)
foreach(lib avformat avcodec swscale avutil)
    list(APPEND fmv_libraries "${fmv_install}/lib/lib${lib}.a")
endforeach()
ExternalProject_Add(disc_codecs
    SOURCE_DIR "${dep}/ffmpeg"
    DOWNLOAD_COMMAND ""
    CONFIGURE_COMMAND <SOURCE_DIR>/configure --prefix=${fmv_install}
        --enable-cross-compile --target-os=android --arch=aarch64
        --cc=${ndk_bin}/aarch64-linux-android${fmv_api}-clang
        --ar=${CMAKE_AR} --ranlib=${CMAKE_RANLIB} --nm=${CMAKE_NM} --strip=${CMAKE_STRIP}
        --disable-everything --disable-autodetect --disable-network --disable-programs
        --disable-doc --disable-debug --disable-avdevice --disable-avfilter --disable-swresample
        --enable-pic --enable-demuxer=str,avi --enable-decoder=mdec,adpcm_xa,adpcm_psx,mjpeg,pcm_s16le
        --enable-protocol=file,subfile
    BUILD_COMMAND ${FFMPEG_MAKE} -j6
    INSTALL_COMMAND ${FFMPEG_MAKE} install
    BUILD_BYPRODUCTS ${fmv_libraries}
)
# Use the game's existing list of IJG library sources.
file(STRINGS ${src}/premake_libjpeg.lua jpeg_list REGEX "JPEG_DIR.*[.]c\"")
foreach(entry IN LISTS jpeg_list)
    string(REGEX REPLACE ".*\"/([^\"]+)\".*" "\\1" filename "${entry}")
    list(APPEND jpeg_sources ${dep}/jpeg/${filename})
endforeach()
configure_file(${dep}/jpeg/jconfig.txt jconfig.h COPYONLY)
add_library(jpeg STATIC ${jpeg_sources})
target_include_directories(jpeg PUBLIC ${dep}/jpeg ${CMAKE_CURRENT_BINARY_DIR})

add_library(main SHARED native/quest.cpp native/runtime.cpp)
add_enhanced_game(main)
add_dependencies(main disc_codecs)
target_include_directories(main PRIVATE "${fmv_install}/include")
set(loader ${dep}/loader/prefab/modules)
add_library(openxr_loader SHARED IMPORTED)
set_target_properties(openxr_loader PROPERTIES IMPORTED_LOCATION ${loader}/openxr_loader/libs/android.arm64-v8a/libopenxr_loader.so)
target_include_directories(main PRIVATE native ${loader}/headers/include)
target_compile_options(main PRIVATE -O2)
target_compile_definitions(main PRIVATE BUILD_CONFIGURATION_STRING="Quest")
target_link_libraries(main PRIVATE SDL2 OpenAL jpeg openxr_loader android log GLESv3 EGL ${fmv_libraries})

include(../cmake/DiscImport.cmake)
include(../cmake/Driver1.cmake)
target_link_libraries(driver1_import PRIVATE ps1_disc)
target_link_libraries(main PRIVATE driver1_game_reader)
add_dependencies(driver1_import disc_codecs)
target_include_directories(driver1_import PRIVATE "${fmv_install}/include")
add_library(gamedisc SHARED native/disc_import.cpp)
# AGP discovers shared libraries for APK packaging from the JNI target's direct dependencies.
target_link_libraries(gamedisc PRIVATE driver1_import driver2_import driver1_replay_core "${fmv_install}/lib/libavutil.a")
