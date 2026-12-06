cmake_minimum_required(VERSION 3.16)
project(cprot_auto_sdk LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(sdk sdk.cpp)
