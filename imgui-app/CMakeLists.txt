cmake_minimum_required(VERSION 3.10)
project(SmartTracker)


set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)


find_package(PkgConfig REQUIRED)
pkg_check_modules(ZMQ REQUIRED libzmq)
pkg_check_modules(GLFW REQUIRED glfw3)
find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)
find_package(nlohmann_json REQUIRED)


set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
set(IMPLOT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/implot)
set(IMGUI_BACKENDS_DIR ${IMGUI_DIR}/backends)

include_directories(
    ${ZMQ_INCLUDE_DIRS}
    ${GLFW_INCLUDE_DIRS}
    ${IMGUI_DIR}
    ${IMPLOT_DIR}
    ${IMGUI_BACKENDS_DIR}
)

set(SOURCES
    src/main.cpp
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


add_executable(tracker_app ${SOURCES})

target_link_libraries(tracker_app 
    ${ZMQ_LIBRARIES} 
    ${GLFW_LIBRARIES} 
    OpenGL::GL 
    Threads::Threads 
    nlohmann_json::nlohmann_json
)

message(STATUS "ZMQ found: ${ZMQ_LIBRARIES}")
message(STATUS "GLFW found: ${GLFW_LIBRARIES}")