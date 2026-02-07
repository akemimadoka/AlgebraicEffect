cmake_minimum_required(VERSION 3.20.0)

project(AlgebraicEffect CXX)

option(AlgebraicEffect_EnableTests "Enable tests for AlgebraicEffect" ON)

add_library(AlgebraicEffect INTERFACE)
target_include_directories(AlgebraicEffect INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<INSTALL_INTERFACE:include>
)
target_compile_features(AlgebraicEffect INTERFACE cxx_std_20)

if(AlgebraicEffect_EnableTests)
    enable_testing()
    add_subdirectory(tests)
endif()

install(TARGETS AlgebraicEffect EXPORT AlgebraicEffectTargets)
install(DIRECTORY src DESTINATION include)
