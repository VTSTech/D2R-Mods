cmake_minimum_required(VERSION 3.29)

project(AuctionHouse LANGUAGES CXX RC)

# The D2RLoader PluginSDK (https://github.com/D2RLoader/PluginSDK). By default it
# is expected at external/PluginSDK; override with -DD2RLOADER_SDK=<path> or the
# D2RLOADER_SDK environment variable.
if(NOT D2RLOADER_SDK)
	if(DEFINED ENV{D2RLOADER_SDK})
		set(D2RLOADER_SDK "$ENV{D2RLOADER_SDK}" CACHE PATH "Path to the D2RLoader PluginSDK")
	elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/PluginSDK/CMakeLists.txt")
		set(D2RLOADER_SDK "${CMAKE_CURRENT_SOURCE_DIR}/external/PluginSDK" CACHE PATH "Path to the D2RLoader PluginSDK")
	endif()
endif()
if(NOT D2RLOADER_SDK)
	message(FATAL_ERROR
		"D2RLoader PluginSDK not found. Get it with:\n"
		"  git clone https://github.com/D2RLoader/PluginSDK external/PluginSDK\n"
		"or point -DD2RLOADER_SDK=<path> at an existing checkout.")
endif()
add_subdirectory("${D2RLOADER_SDK}" D2RLPluginSDK-build)

add_library(auction-house SHARED
	src/ah_plugin.h
	src/ah_globals.cpp
	src/ah_core.cpp
	src/ah_tasks.cpp
	src/ah_runtime.cpp
	src/ah_commands.cpp
	src/ah_entry.cpp
	src/ah_json.h
	src/ah_sha256.h
	src/ah_snapshot.h
	src/ah_layout.h
	manifest.rc
)
target_link_libraries(auction-house PRIVATE D2RLPlugin::D2RLPlugin winhttp)

# The released plugin is a single file named vtstech-auction-house.dll.
set_target_properties(auction-house PROPERTIES OUTPUT_NAME vtstech-auction-house PREFIX "")

# Fully static: the plugin folder has no mingw runtime DLLs next to it, and a
# missing libstdc++-6.dll makes Windows refuse the plugin with error 126.
if(WIN32 AND NOT MSVC)
	target_link_options(auction-house PRIVATE -static-libgcc -static-libstdc++ -static)
endif()