cmake_minimum_required(VERSION 3.21)

project(nevo_client_qt VERSION 0.1.0 LANGUAGES CXX)

# 独立构建时用 C++17 足够；作为主工程子目录时沿用根工程的 C++20（ClientCore 需要协程）
if(NOT CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.6 REQUIRED COMPONENTS Core Gui Qml Quick)

qt_add_executable(nevo_client_qt
    src/main.cpp
    src/windowcontrol.h
    src/windowcontrol.cpp
    src/screencapture.h
    src/screencapture.cpp
)

# ---------------------------------------------------------------
# 协议层：仅当主工程提供了 nevo_client（C++ 客户端核心）时才接入
#   cmake -DNEVO_BUILD_QT_CLIENT=ON ...   → 链接真实协议，net 上下文属性可用
#   独立构建 client-qt/                  → 纯 UI 模板，回退 mock 数据
# ---------------------------------------------------------------
if(TARGET nevo_client)
    message(STATUS "client-qt: linking nevo_client (live protocol)")
    target_sources(nevo_client_qt PRIVATE
        src/netsession.h
        src/netsession.cpp
    )
    target_link_libraries(nevo_client_qt PRIVATE nevo_client)
    target_compile_definitions(nevo_client_qt PRIVATE NEVO_HAVE_CLIENT_CORE=1)
else()
    message(STATUS "client-qt: nevo_client target not found -> UI only (mock data)")
endif()

target_link_libraries(nevo_client_qt PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
)

# Windows 11：无边框窗口圆角 + 深色边框（DWM）
if(WIN32)
    # dwmapi: 圆角/深色边框/亚克力；winmm: 加入/退出频道音效（本机没有 Qt Multimedia）
    target_link_libraries(nevo_client_qt PRIVATE dwmapi winmm ole32)

    # 可执行文件图标（资源编译器把 ico 塞进 exe，资源管理器/任务栏都认）
    target_sources(nevo_client_qt PRIVATE assets/icon.rc)
endif()

set_target_properties(nevo_client_qt PROPERTIES
    WIN32_EXECUTABLE ON
    OUTPUT_NAME "nevo-client-qt"
)

# QML 以文件形式随二进制发布（模板阶段便于热改，后续可改为 qmlcachegen 资源）
add_custom_command(TARGET nevo_client_qt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.ico
            $<TARGET_FILE_DIR:nevo_client_qt>/assets/icon.ico
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png
            $<TARGET_FILE_DIR:nevo_client_qt>/assets/icon.png
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_CURRENT_SOURCE_DIR}/qml
            $<TARGET_FILE_DIR:nevo_client_qt>/qml
    COMMENT "sync qml/ next to the executable"
)

# 字体子集（SF Pro Text + PingFang SC）随二进制发布，由 assets/fonttools/build_fonts.py 生成
add_custom_command(TARGET nevo_client_qt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts
            $<TARGET_FILE_DIR:nevo_client_qt>/assets/fonts
    COMMENT "sync assets/fonts/ next to the executable"
)

# 音效（加入/退出频道），由 assets/sounds/*.wav 提供
add_custom_command(TARGET nevo_client_qt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/sounds
            $<TARGET_FILE_DIR:nevo_client_qt>/assets/sounds
    COMMENT "sync assets/sounds/ next to the executable"
)
