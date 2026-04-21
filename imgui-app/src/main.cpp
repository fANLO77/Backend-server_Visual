#include <iostream>
#include <thread>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include "imgui_impl_opengl3.h"

#include "common/types.h"
#include "common/utils.h"
#include "curl_wrapper/curl_wrapper.h"
#include "database/database.h"
#include "zmq_server/zmq_server.h"
#include "telemetry/telemetry.h"
#include "map_tiles/map_tiles.h"
#include "ui/ui.h"

std::vector<TelemetrySession*> all_sessions;
std::mutex global_sessions_mtx;

std::atomic<bool> db_connected_status(false);
std::atomic<bool> db_last_check_failed(false);
bool db_connected_status_ui = false;
std::mutex db_status_mtx;

std::atomic<bool> running(true);
std::atomic<long long> last_packet_received_time(0);
std::atomic<int> total_packets_received(0);

int main() {
    log_message("INFO", "Application starting");

    if (!glfwInit()) {
        log_message("ERROR", "Failed to initialize GLFW");
        return 1;
    }

    GLFWwindow* window = glfwCreateWindow(1280, 900, "Smart Tracker Monitor", nullptr, nullptr);
    if (!window) {
        log_message("ERROR", "Failed to create window");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);

    InitUI(window);

    TelemetrySession* live = CreateSession("LIVE (Real-time)");
    {
        std::lock_guard<std::mutex> lock(global_sessions_mtx);
        all_sessions.push_back(live);
    }

    fs::create_directories(cacheDir);
    CurlGlobalInit();
    StartTileWorker();

    std::thread server_thread(StartZMQServer);

    log_message("INFO", "Entering main loop");

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        RenderMainWindow(window);

        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    log_message("INFO", "Shutting down");
    running = false;

    if (server_thread.joinable()) {
        server_thread.join();
    }
    StopTileWorker();

    for (auto& [id, tile] : tileCache) {
        if (tile.id) glDeleteTextures(1, &tile.id);
    }

    CleanupUI();
    glfwDestroyWindow(window);
    glfwTerminate();
    CurlGlobalCleanup();

    ClearAllSessions();

    log_message("INFO", "Application terminated");
    return 0;
}