cmake_minimum_required(VERSION 3.20)
project(mxs2mxb CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static runtime so the .exe runs on a PC without the Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(mxs2mxb src/main.cpp third_party/lodepng/lodepng.cpp)
target_include_directories(mxs2mxb PRIVATE third_party/lodepng)
if(MSVC)
  target_compile_options(mxs2mxb PRIVATE /W3 /utf-8)
  target_compile_definitions(mxs2mxb PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()
