cmake_minimum_required(VERSION 3.20)

project(lobby_client_for_bsnes_with_rollback_netcode
    VERSION 0.1.0
    DESCRIPTION "Standalone bsnes Fightcade-style lobby with rollback netcode"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(SDL2 REQUIRED)

# Dear ImGui static library (SDL2 + SDL_Renderer2 backend)
set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
add_library(imgui STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
    ${IMGUI_DIR}/backends/imgui_impl_sdlrenderer2.cpp
)
target_include_directories(imgui
    PUBLIC
        ${IMGUI_DIR}
        ${IMGUI_DIR}/backends
)
target_link_libraries(imgui PUBLIC SDL2::SDL2)

add_executable(rollback_client WIN32
    src/main.cpp
    src/app/Application.cpp
    src/core/CoreHost.cpp
    src/core/EmulatorRegistry.cpp
    src/core/SpeedrunStore.cpp
    src/netcode/AutoUpdater.cpp
    src/netcode/LobbyClient.cpp
    src/netcode/RollbackSession.cpp
    src/netcode/RomPackSync.cpp
    src/netcode/UpnpMapper.cpp
    src/netcode/VoiceChat.cpp
    src/ui/Theme.cpp
    src/ui/TextureAtlas.cpp
    src/ui/FileDialogs.cpp
    src/ui/LobbyView.cpp
    src/ui/ChannelsView.cpp
    src/ui/Modals.cpp
    src/ui/SpeedrunView.cpp
    src/ui/KothView.cpp
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/branding.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/branding.cmake")
endif()
if(NOT DEFINED ROLLBACK_CLIENT_EXE_NAME)
    set(ROLLBACK_CLIENT_EXE_NAME "rollback_client")
endif()
set_target_properties(rollback_client PROPERTIES OUTPUT_NAME "${ROLLBACK_CLIENT_EXE_NAME}")

target_include_directories(rollback_client
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann_json/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb
)

target_link_libraries(rollback_client
    PRIVATE
        SDL2::SDL2main
        SDL2::SDL2
        imgui
)

if(WIN32)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/bbattle.ico")
        target_sources(rollback_client PRIVATE src/app/app_icon.rc)
    endif()
    target_link_libraries(rollback_client PRIVATE ws2_32 winhttp)
endif()

if(MSVC)
    target_compile_options(rollback_client PRIVATE /W4)
else()
    target_compile_options(rollback_client PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Copy runtime assets next to the executable
add_custom_command(TARGET rollback_client POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/assets
        $<TARGET_FILE_DIR:rollback_client>/assets
)
