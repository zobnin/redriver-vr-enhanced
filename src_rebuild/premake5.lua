-- Visual Studio project for the Windows desktop build.
require "premake_modules/usage"

SDL2_DIR = os.getenv("SDL2_DIR") or "dependencies/SDL2"
OPENAL_DIR = os.getenv("OPENAL_DIR") or "dependencies/openal-soft"
JPEG_DIR = os.getenv("JPEG_DIR") or "dependencies/jpeg"

GAME_REGION = os.getenv("GAME_REGION") or "NTSC_VERSION"
if GAME_REGION ~= "NTSC_VERSION" and GAME_REGION ~= "PAL_VERSION" then
    error("GAME_REGION must be NTSC_VERSION or PAL_VERSION")
end

workspace "REDRIVER2"
    location "build"
    configurations { "Debug", "Release", "Release_dev" }
    platforms { "x86", "x64" }
    startproject "REDRIVER2"
    disablewarnings { "4996", "4554", "4244", "4101", "4838", "4309" }

    filter "platforms:x86"
        architecture "x86"

    filter "platforms:x64"
        architecture "x86_64"

    filter "configurations:Debug"
        defines { "_DEBUG", "DEBUG" }
        symbols "On"

    filter "configurations:Release or Release_dev"
        defines { "NDEBUG" }

    filter "configurations:Release_dev"
        symbols "On"

    filter {}

include "premake_libjpeg.lua"
include "premake5_psycross.lua"

project "REDRIVER2"
    kind "WindowedApp"
    language "C++"
    cppdialect "C++17"
    targetdir "bin/%{cfg.buildcfg}"
    entrypoint "mainCRTStartup"
    uses { "PsyCross" }
    links { "jpeg" }
    includedirs { "Game", ".", SDL2_DIR.."/include", OPENAL_DIR.."/include", JPEG_DIR }
    defines { GAME_REGION, 'BUILD_CONFIGURATION_STRING="%{cfg.buildcfg}"' }
    linkoptions { "/SAFESEH:NO" }
    files {
        "Game/**.h",
        "Game/**.c",
        "driver1/runtime/vehicle_physics.cpp",
        "driver1/runtime/scenery_contacts.cpp",
        "driver1/runtime/chassis.cpp",
        "driver1/runtime/controls.cpp",
        "driver1/runtime/denting.cpp",
        "driver1/runtime/damage.cpp",
        "driver1/runtime/mission_rules.cpp",
        "driver1/runtime/fixtures.cpp",
        "utils/**.h",
        "utils/**.cpp",
        "utils/**.c",
        "redriver2_psxpc.cpp",
        "platform/Windows/resource.h",
        "platform/Windows/Resource.rc",
        "platform/Windows/main.ico"
    }

    filter "configurations:Debug or Release_dev"
        defines { "DEBUG_OPTIONS", "COLLISION_DEBUG", "CUTSCENE_RECORDER" }

    filter "configurations:Debug"
        targetsuffix "_dbg"

    filter "configurations:Release_dev"
        targetsuffix "_dev"

    filter "configurations:Release or Release_dev"
        optimize "Speed"

    filter "files:**.c"
        compileas "C++"
