set(d1root "${CMAKE_CURRENT_LIST_DIR}/../src_rebuild/driver1")
add_library(driver1_game_reader STATIC "${d1root}/game_import.cpp")
target_link_libraries(driver1_game_reader PRIVATE ps1_disc)
add_library(driver1_import STATIC
    "${d1root}/import.cpp" "${d1root}/credits_import.cpp"
    "${d1root}/converter/d1_convert.cpp" "${d1root}/converter/d1_height.cpp"
    "${d1root}/converter/d1_map.cpp" "${d1root}/converter/d1_roads.cpp"
    "${d1root}/converter/lev_file.cpp" "${d1root}/converter/lev_writer.cpp")
target_link_libraries(driver1_import PRIVATE driver1_game_reader)
target_include_directories(driver1_import PUBLIC "${d1root}")
target_compile_options(driver1_import PRIVATE -fno-strict-aliasing -fvisibility=hidden)
# A fused multiply-add can round a fitted road slope to a different PS1 plane.
# Use the same rounding for desktop and headset disc imports.
set_source_files_properties("${d1root}/converter/d1_height.cpp" PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")


# Run the original disc only during import. The game library never links the PS1 core.
set(replay_src "${dep}/replay_core")
find_program(replay_make NAMES gmake make REQUIRED)
set(replay_cc "${CMAKE_C_COMPILER}")
set(replay_platform_args)
if(ANDROID)
    set(replay_cc "${ndk_bin}/aarch64-linux-android${fmv_api}-clang")
    list(APPEND replay_platform_args LIBPTHREAD= LIBDL=-ldl)
endif()
set(replay_lib "${CMAKE_CURRENT_BINARY_DIR}/replay/libdriver1_replay.so")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/replay")
add_custom_command(OUTPUT "${replay_lib}"
    COMMAND "${replay_make}" -s -j4 -f Makefile.libretro platform=unix
        "CC=${replay_cc}" "TARGET=${replay_lib}" "OBJDIR=${CMAKE_CURRENT_BINARY_DIR}/replay/obj"
        DYNAREC=0 HAVE_CHD=0 HAVE_PHYSICAL_CDROM=0 USE_ASYNC_CDROM=0 USE_ASYNC_GPU=0 USE_ASYNC_SPU=0
        "EXTRA_LDFLAGS=-Wl,-soname,libdriver1_replay.so" ${replay_platform_args}
    WORKING_DIRECTORY "${replay_src}" DEPENDS "${replay_src}/Makefile.libretro" VERBATIM)
add_custom_target(build_replay_core DEPENDS "${replay_lib}")
add_library(driver1_replay_core SHARED IMPORTED)
set_target_properties(driver1_replay_core PROPERTIES IMPORTED_LOCATION "${replay_lib}")
add_dependencies(driver1_replay_core build_replay_core)
target_include_directories(driver1_import PRIVATE "${replay_src}/deps/libretro-common/include")
target_link_libraries(driver1_import PRIVATE driver1_replay_core)
