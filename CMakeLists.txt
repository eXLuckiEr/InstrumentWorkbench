cmake_minimum_required(VERSION 3.21)
project(InstrumentWorkbench VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# QRhi (the GPU plot renderer) is Qt Gui private API: the application is tied to the Qt build it
# was compiled with, which is fine because Qt is shipped together with it. See docs/plot.md.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Svg
             OPTIONAL_COMPONENTS LinguistTools ShaderTools GuiPrivate)
qt_standard_project_setup()   # AUTOMOC / AUTOUIC / AUTORCC on

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(IwpPlugin)

# Translations (.ts -> .qm embedded into every module). Needs Qt Linguist Tools (Qt >= 6.7);
# without them the application is simply English only.
if(Qt6LinguistTools_FOUND AND Qt6_VERSION VERSION_GREATER_EQUAL 6.7)
    set(IWP_TRANSLATIONS ON)
else()
    set(IWP_TRANSLATIONS OFF)
    message(STATUS "Qt Linguist Tools not found (or Qt < 6.7): translations are not built")
endif()

# Everything (host, sdk, plugins) lands in one runtime tree:
#   bin/<config>/iwp_host, bin/<config>/libiwp_sdk, bin/<config>/plugins/*
set(IWP_OUTPUT_DIR "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")

# Product profile = list of plugins that are built and shipped.
# IWP can also be built as part of another project (a private repository with closed plugins that
# adds this one as a git submodule, see docs/private_plugins.md). Such a project sets, before
# add_subdirectory(<this repository>):
#   IWP_PRODUCT_FILE  - its own product profile (overrides IWP_PRODUCT);
#   IWP_PLUGIN_ROOTS  - its own plugin directories, searched after plugins/ of this repository.
# Nothing here refers to those projects: without the two variables the build is exactly the open one.
set(IWP_PRODUCT "full" CACHE STRING "Product profile (products/<name>.cmake)")
set(IWP_PRODUCT_FILE "" CACHE FILEPATH "Product profile file outside the repository (overrides IWP_PRODUCT)")
set(IWP_PLUGIN_ROOTS "" CACHE STRING "Extra plugin directories (list), searched after plugins/")
if(IWP_PRODUCT_FILE)
    get_filename_component(_iwp_product_file "${IWP_PRODUCT_FILE}" ABSOLUTE)
    get_filename_component(_iwp_product_name "${IWP_PRODUCT_FILE}" NAME_WE)
else()
    set(_iwp_product_file "${PROJECT_SOURCE_DIR}/products/${IWP_PRODUCT}.cmake")
    set(_iwp_product_name "${IWP_PRODUCT}")
endif()
if(NOT EXISTS "${_iwp_product_file}")
    message(FATAL_ERROR "Unknown product '${_iwp_product_name}': ${_iwp_product_file} not found")
endif()
include("${_iwp_product_file}")   # defines IWP_PLUGINS
message(STATUS "IWP product: ${_iwp_product_name}; plugins: ${IWP_PLUGINS}")

add_subdirectory(sdk)
add_subdirectory(host)

set(_iwp_roots "${PROJECT_SOURCE_DIR}/plugins")
foreach(_root IN LISTS IWP_PLUGIN_ROOTS)
    get_filename_component(_root "${_root}" ABSOLUTE)
    list(APPEND _iwp_roots "${_root}")
endforeach()

foreach(_plugin IN LISTS IWP_PLUGINS)
    set(_found "")
    foreach(_root IN LISTS _iwp_roots)
        if(EXISTS "${_root}/${_plugin}/CMakeLists.txt")
            list(APPEND _found "${_root}/${_plugin}")
        endif()
    endforeach()
    list(LENGTH _found _count)
    if(_count EQUAL 0)
        message(FATAL_ERROR "Plugin '${_plugin}' listed in product '${_iwp_product_name}' was not found in: ${_iwp_roots}")
    elseif(_count GREATER 1)
        message(FATAL_ERROR "Plugin '${_plugin}' exists in more than one plugin directory: ${_found}")
    endif()
    if(_found STREQUAL "${PROJECT_SOURCE_DIR}/plugins/${_plugin}")
        add_subdirectory("plugins/${_plugin}")
    else()
        # A directory outside this source tree needs its own place in the build tree.
        add_subdirectory("${_found}" "${PROJECT_BINARY_DIR}/external_plugins/${_plugin}")
        message(STATUS "IWP: external plugin ${_plugin} from ${_found}")
    endif()
endforeach()

# Unit tests of the Qt-free core headers: run with ctest, listed in the Qt Creator Tests pane.
option(IWP_BUILD_TESTS "Build the unit tests (tools/*_test.cpp)" ON)
if(IWP_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tools)
endif()
