cmake_minimum_required(VERSION 3.20)
project(LiteView VERSION 1.1.1 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# 资源脚本的相对路径解析
set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} -I${CMAKE_CURRENT_SOURCE_DIR}/res -I/usr/x86_64-w64-mingw32/include --codepage=65001")

add_executable(LiteView WIN32
    src/main.cpp
    src/image_loader.cpp
    src/assoc.cpp
    res/LiteView.rc
)

target_compile_options(LiteView PRIVATE -O2 -Wall -Wextra)
target_compile_definitions(LiteView PRIVATE UNICODE _UNICODE)

target_link_libraries(LiteView PRIVATE
    user32 gdi32 ole32 shell32 shlwapi advapi32
)

# 静态链接运行时，产出单文件绿色 exe，不依赖任何第三方 DLL
# 同时显式开启 DEP / ASLR，避免被启发式引擎判定为可疑加壳程序
target_link_options(LiteView PRIVATE
    -static -static-libgcc -static-libstdc++ -s
    -Wl,--nxcompat -Wl,--dynamicbase -Wl,--high-entropy-va
)

# 命令行解码自检工具（控制台程序，用于 Cloud/CI 环境验证）
add_executable(LiteViewSelfTest src/selftest.cpp src/image_loader.cpp)
target_compile_definitions(LiteViewSelfTest PRIVATE UNICODE _UNICODE)
target_link_libraries(LiteViewSelfTest PRIVATE user32 gdi32 ole32 psapi)
target_link_options(LiteViewSelfTest PRIVATE -static -static-libgcc -static-libstdc++)
