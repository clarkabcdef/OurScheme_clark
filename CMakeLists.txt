cmake_minimum_required(VERSION 4.1.2)
project(Scheme_Pro LANGUAGES CXX)

# TODO Subtask 0: configure C++23, libraries, include paths and the executable.
# message(FATAL_ERROR "Subtask 0: complete CMakeLists.txt before building")

# c++23 设置
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)  # 不支持就报错；
set(CMAKE_OBJCXX_EXTENSIONS OFF)  # 关闭编译器四有扩展，兼容性更好；

# UTILITY 库
add_library(UTILITY
    src/Exception.cpp
    src/Frame.cpp
    src/Datum.cpp
)
target_include_directories(UTILITY PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# SCHEME_LIB 库
add_library(SCHEME_LIB
    src/Reader.cpp
    src/Expander.cpp
    src/Analyzer.cpp
    src/Evaluator.cpp
)
target_include_directories(SCHEME_LIB PUBLIC ${CMAKE_CURRENT_SOURCE_DIR/include})
target_link_libraries(SCHEME_LIB PUBLIC UTILITY)

# main.cpp 和 oj_main.cpp
add_executable(SCHEME_INT src/main.cpp)
target_link_libraries(SCHEME_INT PRIVATE SCHEME_LIB)

add_executable(code src/oj_main.cpp)
target_link_libraries(code PRIVATE SCHEME_LIB)
set_target_properties(code PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR})

