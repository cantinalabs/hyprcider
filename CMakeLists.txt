cmake_minimum_required(VERSION 3.24)
project(hyprmac VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# ---------------------------------------------------------------- third party
include(CheckIncludeFileCXX)
check_include_file_cxx(print HAVE_STD_PRINT)
if(NOT HAVE_STD_PRINT)
  message(STATUS "No <print> in this C++ library; using compat/print-shim")
  include_directories(BEFORE SYSTEM compat/print-shim)
endif()
# hyprutils: only the string helpers hyprlang needs (BSD-3-Clause).
file(GLOB HYPRUTILS_SRC CONFIGURE_DEPENDS third_party/hyprutils/src/string/*.cpp)
add_library(hyprutils_strings STATIC ${HYPRUTILS_SRC})
target_include_directories(hyprutils_strings PUBLIC third_party/hyprutils/include)
set_target_properties(hyprutils_strings PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(hyprutils_strings PRIVATE -w -Wno-c++11-narrowing)

# hyprlang (LGPL-3.0-only): always a shared library so it stays replaceable.
file(GLOB HYPRLANG_SRC CONFIGURE_DEPENDS third_party/hyprlang/src/*.cpp)
add_library(hyprlang SHARED ${HYPRLANG_SRC})
target_include_directories(hyprlang PUBLIC third_party/hyprlang/include PRIVATE third_party/hyprlang/src)
target_compile_definitions(hyprlang PRIVATE HYPRLANG_INTERNAL)
target_link_libraries(hyprlang PRIVATE hyprutils_strings)
target_compile_options(hyprlang PRIVATE -w)
set_target_properties(hyprlang PROPERTIES VERSION 0.6.8 SOVERSION 2)

# Lua 5.5 (MIT), the language Hyprland 0.57 uses for hyprland.lua.
file(GLOB LUA_SRC CONFIGURE_DEPENDS third_party/lua/*.c)
add_library(lua55 STATIC ${LUA_SRC})
target_include_directories(lua55 PUBLIC third_party/lua)
target_compile_options(lua55 PRIVATE -w)
if(APPLE)
  target_compile_definitions(lua55 PRIVATE LUA_USE_MACOSX)
else()
  target_compile_definitions(lua55 PRIVATE LUA_USE_LINUX)
endif()
set_target_properties(lua55 PROPERTIES LINKER_LANGUAGE C)

# ---------------------------------------------------------------- core (portable)
file(GLOB CORE_SRC CONFIGURE_DEPENDS src/core/*.cpp)
# Hyprland's example hyprland.lua, built in: written out on first start, as Hyprland does.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS examples/hyprland.lua)
file(READ examples/hyprland.lua HM_DEFAULT_CONFIG)
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated/DefaultConfig.inc CONTENT "R\"HMCFG(@HM_DEFAULT_CONFIG@)HMCFG\"" @ONLY)
add_library(hyprmac_core STATIC ${CORE_SRC})
target_include_directories(hyprmac_core PUBLIC src third_party/hyprland-values PRIVATE ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(hyprmac_core PUBLIC hyprlang lua55 ${CMAKE_DL_LIBS})
target_compile_options(hyprmac_core PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
find_package(Threads REQUIRED)
target_link_libraries(hyprmac_core PUBLIC Threads::Threads)

# ---------------------------------------------------------------- hyprctl client
add_executable(hyprctl src/hyprctl/main.cpp)
target_compile_options(hyprctl PRIVATE -Wall -Wextra)

# ---------------------------------------------------------------- tests (run anywhere)
enable_testing()
add_executable(hyprmac_tests tests/main.cpp)
target_link_libraries(hyprmac_tests PRIVATE hyprmac_core)
add_test(NAME readme_config COMMAND sh ${CMAKE_SOURCE_DIR}/tests/readme.sh ${CMAKE_SOURCE_DIR})
add_test(NAME core WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/tests COMMAND hyprmac_tests $<TARGET_FILE:hyprctl>)

# ---------------------------------------------------------------- macOS daemon + Dock payload
if(APPLE)
  enable_language(OBJCXX)
  file(GLOB MAC_SRC CONFIGURE_DEPENDS src/macos/*.mm)
  add_executable(hyprmac ${MAC_SRC})
  target_link_libraries(hyprmac PRIVATE hyprmac_core
    "-framework AppKit" "-framework ApplicationServices" "-framework CoreVideo"
    "-framework QuartzCore" "-framework Carbon" "-framework UniformTypeIdentifiers"
    "-F/System/Library/PrivateFrameworks" "-framework SkyLight")
  target_compile_options(hyprmac PRIVATE -fobjc-arc -Wall -Wno-unused-parameter -Wno-deprecated-declarations)
  set_target_properties(hyprmac PROPERTIES BUILD_RPATH "@executable_path" INSTALL_RPATH "@executable_path")


  # Stand-ins for grim, wl-copy, wpctl, ...: one script under each of their names, next to hyprmac.
  set(LINUX_NAMES slurp grim hyprshot grimblast swappy satty hyprpicker wl-copy wl-paste xdg-open gio-open notify-send wpctl pactl
    pamixer amixer brightnessctl light playerctl hyprlock swaylock gtklock waylock loginctl systemctl pidof rofi wofi fuzzel tofi
    bemenu dmenu walker anyrun)
  configure_file(src/linux/hyprmac-linux ${CMAKE_BINARY_DIR}/linux/hyprmac-linux COPYONLY)
  foreach(n ${LINUX_NAMES})
    file(CREATE_LINK hyprmac-linux ${CMAKE_BINARY_DIR}/linux/${n} SYMBOLIC)
  endforeach()

  add_test(NAME linux_commands COMMAND sh ${CMAKE_SOURCE_DIR}/tests/linux.sh ${CMAKE_BINARY_DIR}/linux)

  # cmake --install build --prefix DIR: one folder that can live anywhere
  install(TARGETS hyprmac hyprctl RUNTIME DESTINATION .)
  install(TARGETS hyprlang LIBRARY DESTINATION .)
  install(DIRECTORY ${CMAKE_BINARY_DIR}/linux DESTINATION . USE_SOURCE_PERMISSIONS)
  install(FILES LICENSE NOTICE.md DESTINATION .)

  # Injected into Dock (SIP partly off). Dock is arm64e on Apple Silicon.
  add_library(hyprmac-sa SHARED src/sa/payload.mm)
  target_include_directories(hyprmac-sa PRIVATE src)
  target_link_libraries(hyprmac-sa PRIVATE "-framework Foundation" "-framework CoreGraphics" "-framework CoreVideo"
    "-F/System/Library/PrivateFrameworks" "-framework SkyLight")
  target_compile_options(hyprmac-sa PRIVATE -fobjc-arc)
  set_target_properties(hyprmac-sa PROPERTIES PREFIX "" SUFFIX ".dylib" OSX_ARCHITECTURES "arm64e;x86_64")
endif()
