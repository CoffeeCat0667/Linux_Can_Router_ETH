file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Src/*.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/Src/*.cpp")

add_library(middleware STATIC ${SOURCES}
        Inc/CanBus.h)
target_include_directories(middleware PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Inc")
target_compile_options(middleware PRIVATE -Wall -Wextra)
