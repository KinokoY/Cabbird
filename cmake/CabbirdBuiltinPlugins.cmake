# Built-in package declarations. cabbird_add_plugin owns staging and installation.

set(CABBIRD_PLUGIN_ROOT "${CMAKE_CURRENT_BINARY_DIR}/package")
include("${CMAKE_CURRENT_LIST_DIR}/RemoveRetiredPluginPackages.cmake")
unset(CABBIRD_PLUGIN_ROOT)

if(CABBIRD_BUILD_BUILTIN_PLUGINS)
cabbird_add_plugin(HomeProduction
    SOURCES plugins/HomeProduction/plugin.cpp plugins/HomeProduction/native.cpp
        plugins/HomeProduction/planner.cpp plugins/HomeProduction/ui.cpp
    MANIFEST plugins/HomeProduction/manifest.json
    PACKAGE_NAME HomeProduction
    SHARED_ASSET plugins/shared/assets/names.json)
target_link_libraries(HomeProduction PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(HomeProduction PRIVATE /utf-8)

cabbird_add_plugin(BackgroundMute
    SOURCES plugins/BackgroundMute/plugin.cpp
    MANIFEST plugins/BackgroundMute/manifest.json
    PACKAGE_NAME BackgroundMute)
target_link_libraries(BackgroundMute PRIVATE ole32)
target_compile_options(BackgroundMute PRIVATE /utf-8)

cabbird_add_plugin(NoCameraFade
    SOURCES plugins/NoCameraFade/plugin.cpp
    MANIFEST plugins/NoCameraFade/manifest.json
    PACKAGE_NAME NoCameraFade)

target_link_libraries(NoCameraFade PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(NoCameraFade PRIVATE /utf-8)

cabbird_add_plugin(SpecialKiboMarkers
    SOURCES plugins/SpecialKiboMarkers/plugin.cpp plugins/SpecialKiboMarkers/map_scan.cpp
    MANIFEST plugins/SpecialKiboMarkers/manifest.json
    PACKAGE_NAME SpecialKiboMarkers)
target_link_libraries(SpecialKiboMarkers PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(EggHud
    SOURCES plugins/EggHud/plugin.cpp
    MANIFEST plugins/EggHud/manifest.json
    PACKAGE_NAME EggHud)
target_link_libraries(EggHud PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(EggHud PRIVATE /utf-8)

cabbird_add_plugin(KiboRelease
    SOURCES plugins/KiboRelease/plugin.cpp
            plugins/KiboRelease/release_assist.cpp
            plugins/KiboRelease/release_scan.cpp
    MANIFEST plugins/KiboRelease/manifest.json
    PACKAGE_NAME KiboRelease)
target_link_libraries(KiboRelease PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(FpsUnlock
    SOURCES plugins/FpsUnlock/plugin.cpp
    MANIFEST plugins/FpsUnlock/manifest.json
    PACKAGE_NAME FpsUnlock)
target_link_libraries(FpsUnlock PRIVATE nlohmann_json::nlohmann_json)

if(MSVC AND CABBIRD_ENABLE_PLUGIN_PCH)
    # Shared precompiled header for in-tree builtin plugins (omitting <windows.h>
    # so plugins keep full control over Win32 header inclusion order).
    get_property(_cabbird_pch_targets GLOBAL PROPERTY CABBIRD_RELEASE_PLUGIN_TARGETS)
    set(_cabbird_pch_json_targets)
    set(_cabbird_pch_std_targets)
    foreach(_cabbird_pch_target IN LISTS _cabbird_pch_targets)
        get_target_property(_cabbird_pch_links ${_cabbird_pch_target} LINK_LIBRARIES)
        if(_cabbird_pch_links MATCHES "nlohmann_json")
            list(APPEND _cabbird_pch_json_targets ${_cabbird_pch_target})
        else()
            list(APPEND _cabbird_pch_std_targets ${_cabbird_pch_target})
        endif()
    endforeach()
    set(CABBIRD_PLUGIN_PCH_STUB "${CABBIRD_GENERATED_DIR}/cabbird_plugin_pch_stub.cpp")
    if(NOT EXISTS "${CABBIRD_PLUGIN_PCH_STUB}")
        file(WRITE "${CABBIRD_PLUGIN_PCH_STUB}" "namespace { int cabbird_pch_stub = 0; }\n")
    endif()
    set(_cabbird_pch_common_headers
        $<$<COMPILE_LANGUAGE:CXX>:<algorithm>>
        $<$<COMPILE_LANGUAGE:CXX>:<array>>
        $<$<COMPILE_LANGUAGE:CXX>:<atomic>>
        $<$<COMPILE_LANGUAGE:CXX>:<chrono>>
        $<$<COMPILE_LANGUAGE:CXX>:<cstdint>>
        $<$<COMPILE_LANGUAGE:CXX>:<cstring>>
        $<$<COMPILE_LANGUAGE:CXX>:<filesystem>>
        $<$<COMPILE_LANGUAGE:CXX>:<map>>
        $<$<COMPILE_LANGUAGE:CXX>:<memory>>
        $<$<COMPILE_LANGUAGE:CXX>:<mutex>>
        $<$<COMPILE_LANGUAGE:CXX>:<optional>>
        $<$<COMPILE_LANGUAGE:CXX>:<set>>
        $<$<COMPILE_LANGUAGE:CXX>:<string>>
        $<$<COMPILE_LANGUAGE:CXX>:<string_view>>
        $<$<COMPILE_LANGUAGE:CXX>:<unordered_map>>
        $<$<COMPILE_LANGUAGE:CXX>:<unordered_set>>
        $<$<COMPILE_LANGUAGE:CXX>:<vector>>
        $<$<COMPILE_LANGUAGE:CXX>:<cabbird/sdk/cpp.hpp>>
        $<$<COMPILE_LANGUAGE:CXX>:<cabbird/sdk/localization.hpp>>
        $<$<COMPILE_LANGUAGE:CXX>:<cabbird/sdk/profile.hpp>>)
    if(_cabbird_pch_json_targets)
        add_library(cabbird_pch_plugin_json STATIC "${CABBIRD_PLUGIN_PCH_STUB}")
        target_link_libraries(cabbird_pch_plugin_json PRIVATE Cabbird::sdk nlohmann_json::nlohmann_json)
        target_compile_options(cabbird_pch_plugin_json PRIVATE
            /W4
            $<$<COMPILE_LANGUAGE:CXX>:/Zc:threadSafeInit->
            $<$<COMPILE_LANGUAGE:CXX>:/permissive->
            /EHsc)
        target_precompile_headers(cabbird_pch_plugin_json PRIVATE
            ${_cabbird_pch_common_headers}
            $<$<COMPILE_LANGUAGE:CXX>:<nlohmann/json.hpp>>)
        foreach(_cabbird_pch_target IN LISTS _cabbird_pch_json_targets)
            target_precompile_headers(${_cabbird_pch_target} REUSE_FROM cabbird_pch_plugin_json)
        endforeach()
    endif()
    if(_cabbird_pch_std_targets)
        add_library(cabbird_pch_plugin_std STATIC "${CABBIRD_PLUGIN_PCH_STUB}")
        target_link_libraries(cabbird_pch_plugin_std PRIVATE Cabbird::sdk)
        target_compile_options(cabbird_pch_plugin_std PRIVATE
            /W4
            $<$<COMPILE_LANGUAGE:CXX>:/Zc:threadSafeInit->
            $<$<COMPILE_LANGUAGE:CXX>:/permissive->
            /EHsc)
        target_precompile_headers(cabbird_pch_plugin_std PRIVATE
            ${_cabbird_pch_common_headers})
        foreach(_cabbird_pch_target IN LISTS _cabbird_pch_std_targets)
            target_precompile_headers(${_cabbird_pch_target} REUSE_FROM cabbird_pch_plugin_std)
        endforeach()
    endif()
endif()

endif()

# Each preview build refreshes the same package inventory as the release.
get_property(CABBIRD_BUILTIN_PLUGIN_TARGETS GLOBAL PROPERTY CABBIRD_RELEASE_PLUGIN_TARGETS)
if(TARGET cabbird_platform_preview)
    add_custom_target(cabbird_preview_retired_packages
        COMMAND "${CMAKE_COMMAND}"
            "-DCABBIRD_PLUGIN_ROOT=$<TARGET_FILE_DIR:cabbird_platform_preview>/Cabbird/plugins"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RemoveRetiredPluginPackages.cmake"
        VERBATIM)
    add_dependencies(cabbird_platform_preview cabbird_preview_retired_packages)
    foreach(cabbird_plugin_target IN LISTS CABBIRD_BUILTIN_PLUGIN_TARGETS)
        get_target_property(cabbird_package_name ${cabbird_plugin_target} CABBIRD_PACKAGE_NAME)
        get_target_property(cabbird_manifest ${cabbird_plugin_target} CABBIRD_PACKAGE_MANIFEST)
        get_target_property(cabbird_shared_asset ${cabbird_plugin_target} CABBIRD_PACKAGE_SHARED_ASSET)
        get_filename_component(cabbird_package_source "${cabbird_manifest}" DIRECTORY)
        set(cabbird_preview_package "$<TARGET_FILE_DIR:cabbird_platform_preview>/Cabbird/plugins/${cabbird_package_name}")
        add_custom_target(${cabbird_plugin_target}_preview_package
            COMMAND "${CMAKE_COMMAND}"
                "-DCABBIRD_PACKAGE_SOURCE=${cabbird_package_source}"
                "-DCABBIRD_PACKAGE_MANIFEST=${cabbird_manifest}"
                "-DCABBIRD_PACKAGE_SHARED_ASSET=${cabbird_shared_asset}"
                "-DCABBIRD_PACKAGE_DIRECTORY=${cabbird_preview_package}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/sdk/SyncPluginPackage.cmake"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:${cabbird_plugin_target}>" "${cabbird_preview_package}/plugin.dll"
            DEPENDS ${cabbird_plugin_target}
            VERBATIM)
        add_dependencies(cabbird_platform_preview ${cabbird_plugin_target}_preview_package)
    endforeach()
endif()
