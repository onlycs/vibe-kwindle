cmake_minimum_required(VERSION 3.22)
project(vibe-kwindle LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(ECM REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

include(KDEInstallDirs)
include(KDECMakeSettings)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)
find_package(KF6 REQUIRED COMPONENTS CoreAddons Config GlobalAccel)
find_package(KWin REQUIRED)

# Tiler: a KWin plugin (kwin/plugins), enabled with [Plugins] dwindleEnabled=true
kcoreaddons_add_plugin(dwindle INSTALL_NAMESPACE "kwin/plugins")
target_sources(dwindle PRIVATE
    src/tiler/main.cpp
    src/tiler/tiler.cpp
    src/tiler/tree.cpp
)
target_link_libraries(dwindle PRIVATE
    KWin::kwin
    Qt6::Widgets
    KF6::ConfigCore
    KF6::GlobalAccel
)

# Animations: a KWin effect (kwin/effects/plugins), enabled with [Plugins] dwindleanimEnabled=true
kcoreaddons_add_plugin(dwindleanim INSTALL_NAMESPACE "kwin/effects/plugins")
target_sources(dwindleanim PRIVATE
    src/anim/main.cpp
    src/anim/anim.cpp
)
target_link_libraries(dwindleanim PRIVATE
    KWin::kwin
)
# Effect::paintWindow returns bool since KWin 6.8 (void before).
if(KWin_VERSION VERSION_GREATER_EQUAL 6.8)
    target_compile_definitions(dwindleanim PRIVATE DWINDLE_PAINT_RETURNS_BOOL=1)
endif()
