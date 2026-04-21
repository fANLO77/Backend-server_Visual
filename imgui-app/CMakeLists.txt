cmake_minimum_required(VERSION 3.10)
project(SmartTracker)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Поиск зависимостей
find_package(PkgConfig REQUIRED)
pkg_check_modules(ZMQ REQUIRED libzmq)
pkg_check_modules(GLFW REQUIRED glfw3)
find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)
find_package(nlohmann_json REQUIRED)
find_package(PostgreSQL REQUIRED)
find_package(CURL REQUIRED)

# Пути к ImGui/ImPlot
set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
set(IMPLOT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/implot)
set(IMGUI_BACKENDS_DIR ${IMGUI_DIR}/backends)

# Include directories
include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${ZMQ_INCLUDE_DIRS}
    ${GLFW_INCLUDE_DIRS}
    ${IMGUI_DIR}
    ${IMPLOT_DIR}
    ${IMGUI_BACKENDS_DIR}
    ${PostgreSQL_INCLUDE_DIRS}
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb
)

# Исходники по модулям
set(SOURCES_COMMON
    src/common/utils.cpp
)

set(SOURCES_CURL
    src/curl_wrapper/curl_wrapper.cpp
)

set(SOURCES_DB
    src/database/database.cpp
)

set(SOURCES_ZMQ
    src/zmq_server/zmq_server.cpp
)

set(SOURCES_TELEMETRY
    src/telemetry/telemetry.cpp
)

set(SOURCES_MAP
    src/map_tiles/map_tiles.cpp
)

set(SOURCES_UI
    src/ui/ui.cpp
)

set(SOURCES_IMGUI
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_demo.cpp
    ${IMGUI_BACKENDS_DIR}/imgui_impl_glfw.cpp
    ${IMGUI_BACKENDS_DIR}/imgui_impl_opengl3.cpp
    ${IMPLOT_DIR}/implot.cpp
    ${IMPLOT_DIR}/implot_items.cpp
)

set(SOURCES_MAIN
    src/main.cpp
)

# Сборка
add_executable(tracker_app
    ${SOURCES_MAIN}
    ${SOURCES_COMMON}
    ${SOURCES_CURL}
    ${SOURCES_DB}
    ${SOURCES_ZMQ}
    ${SOURCES_TELEMETRY}
    ${SOURCES_MAP}
    ${SOURCES_UI}
    ${SOURCES_IMGUI}
)

target_link_libraries(tracker_app 
    ${ZMQ_LIBRARIES} 
    ${GLFW_LIBRARIES} 
    OpenGL::GL 
    Threads::Threads 
    nlohmann_json::nlohmann_json
    ${PostgreSQL_LIBRARIES}
    CURL::libcurl
)

# Флаги компиляции (опционально)
target_compile_options(tracker_app PRIVATE -Wall -Wextra)

message(STATUS "ZMQ: ${ZMQ_LIBRARIES}")
message(STATUS "GLFW: ${GLFW_LIBRARIES}")
message(STATUS "PostgreSQL: ${PostgreSQL_LIBRARIES}")
message(STATUS "CURL: ${CURL_LIBRARIES}")