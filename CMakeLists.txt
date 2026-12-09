# Can_Router - armhf (arm-linux-gnueabihf) 交叉构建
#
#   cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/armhf.toolchain.cmake
#   cmake --build build
#
# Middleware -> 静态库 "middleware"（CanBus / UdpJson 都是单头文件）
# Software   -> 静态库 "software"（CAN 路由器业务逻辑）
# Can_Router -> 可执行程序，入口 Entry.cpp

cmake_minimum_required(VERSION 3.16)
project(Can_Router LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(Middleware)
add_subdirectory(Software)

add_executable(Can_Router Entry.cpp)
target_link_libraries(Can_Router PRIVATE software)
