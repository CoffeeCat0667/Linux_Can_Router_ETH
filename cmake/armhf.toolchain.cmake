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

# 静态链接：目标板的 glibc / libstdc++ 往往比编译机旧（如 GLIBC_2.32 缺失），
# 动态链接的产物上去就跑不起来。本项目不用 getaddrinfo / dlopen / NSS，
# 静态链接没有副作用，产物拿到任何 armhf Linux 都能直接跑
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
