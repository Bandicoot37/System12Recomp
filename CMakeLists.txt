cmake_minimum_required(VERSION 3.20)
project(System12Recomp LANGUAGES CXX)
add_executable(System12Recomp src/main.cpp)
target_compile_features(System12Recomp PRIVATE cxx_std_20)
