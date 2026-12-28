cmake_minimum_required(VERSION 3.25)
project(tomlplusplus_check LANGUAGES CXX)

find_package(tomlplusplus 3.2.0 REQUIRED)

add_executable(tomlplusplus_check main.cpp)
target_compile_features(tomlplusplus_check PRIVATE cxx_std_20)
target_compile_definitions(tomlplusplus_check PRIVATE TOML_EXCEPTIONS=0)
target_link_libraries(tomlplusplus_check PRIVATE tomlplusplus::tomlplusplus)
