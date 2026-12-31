cmake_minimum_required(VERSION 3.21)
project(KuroMDRenu LANGUAGES CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Kuro MDRenu targets x64 only")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)

# Integrated static module: PlayerControl V2.1 core
add_library(pc2_core STATIC
    src/pc2/config.cpp
    src/pc2/input.cpp
    src/pc2/loader_guard.cpp
    src/pc2/ragdoll_session.cpp
    src/pc2/vehicle_controller.cpp
    src/pc2/vehicle_priority.cpp
    src/pc2/controller.cpp
    src/pc2/vise_game_api.cpp
)
target_include_directories(pc2_core PUBLIC src/pc2 sdk/vise)
if(MSVC)
    target_compile_options(pc2_core PRIVATE /W4 /WX /utf-8)
endif()

# Integrated static module: CameraFix v0.1 core
add_library(cf_core STATIC
    src/cf/config.cpp
    src/cf/policy.cpp
    src/cf/detour.cpp
    src/cf/target_image.cpp
    src/cf/loader_guard.cpp
    src/cf/vise_bridge.cpp
)
target_include_directories(cf_core PUBLIC src/cf sdk/vise)
if(MSVC)
    target_compile_options(cf_core PRIVATE /W4 /WX /utf-8)
endif()

# Integrated static module: PhoneTrace V3 live-capture core (opt-in, host-managed VISE hooks)
add_library(pt_core STATIC
    src/pt/pt_config.cpp
    src/pt/pt_rolling.cpp
    src/pt/pt_sha256.cpp
    src/pt/pt_trace.cpp
)
target_include_directories(pt_core PUBLIC src/pt sdk/vise)
target_link_libraries(pt_core PUBLIC cf_core)
if(MSVC)
    target_compile_options(pt_core PRIVATE /W4 /WX /utf-8)
endif()

# Integrated static module: Combat Trace Finder V2 (DevMode opt-in, 10 host-managed VISE hooks C01..C10)
add_library(ct_core STATIC
    src/ct/ct_rolling.cpp
    src/ct/ct_trace.cpp
    src/pt/pt_sha256.cpp
)
target_include_directories(ct_core PUBLIC src/ct sdk/vise)
target_link_libraries(ct_core PUBLIC cf_core)
if(MSVC)
    target_compile_options(ct_core PRIVATE /W4 /WX /utf-8)
endif()

# Integrated static module: Upstream Kerosene v0.14.0 No Restricted Areas (VISE port, 47 checks, dormant when OFF)
add_library(ra_core STATIC
    src/ra/ra_engine.cpp
)
target_include_directories(ra_core PUBLIC src/ra sdk/vise)
if(MSVC)
    target_compile_options(ra_core PRIVATE /W4 /WX /utf-8)
endif()

# Core Kuro MDRenu library (menu model, unified config, Story Lock, coexistence, split target image, overlay policy, Goal-Context DnD v3, Kerosene 1:1 Saved Vehicles)
add_library(kuro_core STATIC
    src/camera_diag.cpp
    src/dnd/phone_dnd.cpp
    src/dnd/vise_phone_dnd_ops.cpp
    src/menu_model.cpp
    src/game_bridge.cpp
    src/config.cpp
    src/coexistence.cpp
    src/integration.cpp
    src/input.cpp
    src/input_guard.cpp
    src/loader_guard.cpp
    src/overlay_policy.cpp
    src/paynspray_diag.cpp
    src/saved_vehicles/kerosene_vmods.cpp
    src/saved_vehicles/plate_compat.cpp
    src/saved_vehicles/saved_vehicles.cpp
    src/saved_vehicles/saved_vehicles_store.cpp
    src/target_image.cpp
    src/unlocks.cpp
    src/vehicle_diag.cpp
    src/vehicle_reg.cpp
    src/vehicle_reg_pns.cpp
    src/vehicle_reg_pns_dev.cpp
    src/vise_game.cpp
)
target_include_directories(kuro_core PUBLIC src sdk/vise)
target_link_libraries(kuro_core PUBLIC pc2_core cf_core ra_core)
if(MSVC)
    target_compile_options(kuro_core PRIVATE /W4 /WX /utf-8)
endif()

# Single merged VISE v1.2.2 C ABI 1.11 plugin (backward-compatible with ABI 1.1..1.11; zero ViceHook.dll dependency)
add_library(KuroMDRenu SHARED
    src/main.cpp
    src/overlay.cpp
)
target_link_libraries(KuroMDRenu PRIVATE kuro_core pc2_core cf_core pt_core ct_core ra_core user32 gdi32 gdiplus)
set_target_properties(KuroMDRenu PROPERTIES OUTPUT_NAME "KuroMDRenu" SUFFIX ".asi" PREFIX "")
if(MSVC)
    target_compile_options(KuroMDRenu PRIVATE /W4 /WX /utf-8)
endif()

enable_testing()

add_executable(kuro_tests tests/test_main.cpp)
target_link_libraries(kuro_tests PRIVATE kuro_core pc2_core cf_core user32)
if(MSVC)
    target_compile_options(kuro_tests PRIVATE /W4 /WX /utf-8)
endif()
add_test(NAME kuro_tests COMMAND kuro_tests)

add_executable(pc2_tests tests/test_pc2.cpp)
target_link_libraries(pc2_tests PRIVATE pc2_core user32)
if(MSVC)
    target_compile_options(pc2_tests PRIVATE /W4 /WX /utf-8)
endif()
add_test(NAME pc2_tests COMMAND pc2_tests)

add_executable(cf_tests tests/test_cf.cpp)
target_link_libraries(cf_tests PRIVATE cf_core user32)
if(MSVC)
    target_compile_options(cf_tests PRIVATE /W4 /WX /utf-8)
endif()
add_test(NAME cf_tests COMMAND cf_tests)

add_executable(pt_tests tests/test_pt.cpp)
target_link_libraries(pt_tests PRIVATE pt_core cf_core user32)
if(MSVC)
    target_compile_options(pt_tests PRIVATE /W4 /WX /utf-8)
endif()
add_test(NAME pt_tests COMMAND pt_tests)

add_executable(ct_tests tests/test_ct.cpp)
target_link_libraries(ct_tests PRIVATE ct_core cf_core user32)
if(MSVC)
    target_compile_options(ct_tests PRIVATE /W4 /WX /utf-8)
endif()
add_test(NAME ct_tests COMMAND ct_tests)

add_executable(saved_vehicles_tests tests/test_saved_vehicles.cpp)
target_link_libraries(saved_vehicles_tests PRIVATE kuro_core pc2_core cf_core user32)
if(MSVC)
    target_compile_options(saved_vehicles_tests PRIVATE /W4 /WX /utf-8)
endif()
add_test(NAME saved_vehicles_tests COMMAND saved_vehicles_tests)

add_executable(dnd_tests tests/test_dnd.cpp)
target_link_libraries(dnd_tests PRIVATE kuro_core pc2_core cf_core user32)
if(MSVC)
    target_compile_options(dnd_tests PRIVATE /W4 /WX /utf-8)
endif()
add_test(NAME dnd_tests COMMAND dnd_tests)

add_executable(ra_tests tests/test_ra.cpp)
target_link_libraries(ra_tests PRIVATE ra_core user32)
if(MSVC)
    target_compile_options(ra_tests PRIVATE /W4 /WX /utf-8)
endif()
add_test(NAME ra_tests COMMAND ra_tests)

add_executable(kuro_preview tools/preview.cpp src/overlay.cpp)
target_link_libraries(kuro_preview PRIVATE kuro_core pc2_core cf_core user32 gdi32 gdiplus)
if(MSVC)
    target_compile_options(kuro_preview PRIVATE /W4 /WX /utf-8)
endif()
