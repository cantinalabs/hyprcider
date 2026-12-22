cmake_minimum_required(VERSION 3.24)
project(hyprcider VERSION 0.0.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# third party
include(CheckIncludeFileCXX)
check_include_file_cxx(print HAVE_STD_PRINT)
if(NOT HAVE_STD_PRINT)
  message(STATUS "No <print> in this C++ library; using compat/print-shim")
  include_directories(BEFORE SYSTEM compat/print-shim)
endif()
# only the string helpers from hyprutils bsd 3 clause
file(GLOB HYPRUTILS_SRC CONFIGURE_DEPENDS third_party/hyprutils/src/string/*.cpp)
add_library(hyprutils_strings STATIC ${HYPRUTILS_SRC})
target_include_directories(hyprutils_strings PUBLIC third_party/hyprutils/include)
set_target_properties(hyprutils_strings PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(hyprutils_strings PRIVATE -w -Wno-c++11-narrowing)

# hyprlang is lgpl so keep it a shared lib
file(GLOB HYPRLANG_SRC CONFIGURE_DEPENDS third_party/hyprlang/src/*.cpp)
add_library(hyprlang SHARED ${HYPRLANG_SRC})
target_include_directories(hyprlang PUBLIC third_party/hyprlang/include PRIVATE third_party/hyprlang/src)
target_compile_definitions(hyprlang PRIVATE HYPRLANG_INTERNAL)
target_link_libraries(hyprlang PRIVATE hyprutils_strings)
target_compile_options(hyprlang PRIVATE -w)
set_target_properties(hyprlang PROPERTIES VERSION 0.6.8 SOVERSION 2)

# lua 5.5 mit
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

# core
file(GLOB CORE_SRC CONFIGURE_DEPENDS src/core/*.cpp)
# embed the example config so we can write it on first start
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS examples/hyprland.lua)
file(READ examples/hyprland.lua HM_DEFAULT_CONFIG)
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated/DefaultConfig.inc CONTENT "R\"HMCFG(@HM_DEFAULT_CONFIG@)HMCFG\"" @ONLY)
add_library(hyprcider_core STATIC ${CORE_SRC})
target_include_directories(hyprcider_core PUBLIC src third_party/hyprland-values PRIVATE ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(hyprcider_core PUBLIC hyprlang lua55 ${CMAKE_DL_LIBS})
target_compile_definitions(hyprcider_core PUBLIC HM_VERSION="${PROJECT_VERSION}")
target_compile_options(hyprcider_core PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
find_package(Threads REQUIRED)
target_link_libraries(hyprcider_core PUBLIC Threads::Threads)

# hyprctl
add_executable(hyprctl src/hyprctl/main.cpp)
target_compile_options(hyprctl PRIVATE -Wall -Wextra)

# tests
enable_testing()
add_executable(hyprcider_tests tests/main.cpp)
target_link_libraries(hyprcider_tests PRIVATE hyprcider_core)
add_test(NAME readme_config COMMAND sh ${CMAKE_SOURCE_DIR}/tests/readme.sh ${CMAKE_SOURCE_DIR})
add_test(NAME core WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/tests COMMAND hyprcider_tests $<TARGET_FILE:hyprctl>)

# macos daemon and dock payload
if(APPLE)
  enable_language(OBJCXX)
  file(GLOB MAC_SRC CONFIGURE_DEPENDS src/macos/*.mm)
  add_executable(hyprcider ${MAC_SRC})
  target_link_libraries(hyprcider PRIVATE hyprcider_core
    "-framework AppKit" "-framework ApplicationServices" "-framework CoreVideo"
    "-framework QuartzCore" "-framework ImageIO" "-framework Carbon" "-framework UniformTypeIdentifiers"
    "-F/System/Library/PrivateFrameworks" "-framework SkyLight")
  target_compile_options(hyprcider PRIVATE -fobjc-arc -Wall -Wno-unused-parameter -Wno-deprecated-declarations)
  set_target_properties(hyprcider PROPERTIES BUILD_RPATH "@executable_path" INSTALL_RPATH "@executable_path")


  # one script under all the linux command names
  set(LINUX_NAMES slurp grim hyprshot grimblast swappy satty hyprpicker wl-copy wl-paste xdg-open gio-open notify-send wpctl pactl
    pamixer amixer brightnessctl light playerctl hyprlock swaylock gtklock waylock loginctl systemctl pidof rofi wofi fuzzel tofi
    bemenu dmenu walker anyrun)
  configure_file(src/linux/hyprcider-linux ${CMAKE_BINARY_DIR}/linux/hyprcider-linux COPYONLY)
  foreach(n ${LINUX_NAMES})
    file(CREATE_LINK hyprcider-linux ${CMAKE_BINARY_DIR}/linux/${n} SYMBOLIC)
  endforeach()

  add_test(NAME linux_commands COMMAND sh ${CMAKE_SOURCE_DIR}/tests/linux.sh ${CMAKE_BINARY_DIR}/linux)

  # installs to one folder you can put anywhere
  install(TARGETS hyprcider hyprctl RUNTIME DESTINATION .)
  install(TARGETS hyprlang LIBRARY DESTINATION .)
  install(DIRECTORY ${CMAKE_BINARY_DIR}/linux DESTINATION . USE_SOURCE_PERMISSIONS)
  install(FILES LICENSE NOTICE.md DESTINATION .)

  # dock is arm64e on apple silicon
  add_library(hyprcider-sa SHARED src/sa/payload.mm)
  target_include_directories(hyprcider-sa PRIVATE src)
  target_link_libraries(hyprcider-sa PRIVATE "-framework Foundation" "-framework CoreGraphics" "-framework CoreVideo"
    "-F/System/Library/PrivateFrameworks" "-framework SkyLight")
  target_compile_options(hyprcider-sa PRIVATE -fobjc-arc)
  set_target_properties(hyprcider-sa PROPERTIES PREFIX "" SUFFIX ".dylib" OSX_ARCHITECTURES "arm64e;x86_64")
endif()
