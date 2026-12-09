file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Src/*.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/Src/*.cpp")

add_library(software STATIC ${SOURCES})
target_include_directories(software
        PUBLIC  "${CMAKE_CURRENT_SOURCE_DIR}/Inc"
        PRIVATE "${CMAKE_SOURCE_DIR}/third_party")   # nlohmann/json.hpp
target_compile_options(software PRIVATE -Wall -Wextra)
target_link_libraries(software PUBLIC middleware)
