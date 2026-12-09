# Cross-compile for 32-bit ARM hard-float Linux (Debian/Raspbian "armhf").
# The compiler's built-in default is armv7-a + VFP hard-float; add -mcpu/-mfpu
# to CMAKE_C_FLAGS_INIT once the actual SoC is fixed.

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR armhf)

set(CMAKE_C_COMPILER arm-linux-gnueabihf-gcc)
set(CMAKE_CXX_COMPILER arm-linux-gnueabihf-g++)

# ARM32 上 GCC 会对 std::pair 传参的 ABI 变化刷一堆 note，纯噪音，关掉
set(CMAKE_C_FLAGS_INIT   "-Wno-psabi")
set(CMAKE_CXX_FLAGS_INIT "-Wno-psabi")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
