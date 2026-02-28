#include <iostream>
#include <fstream>
#include <thread>
#include <mutex>
#include <zmq.hpp>
#include <nlohmann/json.hpp>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>

using json = nlohmann::json;

struct LocationInfo {
    float lat = 0.0f, lon = 0.0f, alt = 0.0f;
    std::string timestamp = "No data";
    std::mutex mtx; 
};

void run_server(LocationInfo* loc) {
    zmq::context_t context(1);
    zmq::socket_t socket(context, zmq::socket_type::rep);
    socket.bind("tcp://*:5555");

    while (true) {
        zmq::message_t request;
        auto res = socket.recv(request, zmq::recv_flags::none);
        if (res) {
            std::string msg(static_cast<char*>(request.data()), request.size());
            try {
                auto j = json::parse(msg);
                
                std::ofstream f("log.json", std::ios::app);
                f << j.dump() << std::endl;


                std::lock_guard<std::mutex> lock(loc->mtx);
                loc->lat = j.at("lat").get<float>();
                loc->lon = j.at("lon").get<float>();
                loc->alt = j.at("alt").get<float>();
                loc->timestamp = j.value("time", "Captured");

                socket.send(zmq::str_buffer("OK"), zmq::send_flags::none);
            } catch (...) {
                socket.send(zmq::str_buffer("ERROR"), zmq::send_flags::none);
            }
        }
    }
}

void run_gui(LocationInfo* loc) {
    if (!glfwInit()) return;
    GLFWwindow* window = glfwCreateWindow(800, 600, "Tracker", NULL, NULL);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGui::Begin("Smartphone GPS Monitor");
        {
            std::lock_guard<std::mutex> lock(loc->mtx);
            ImGui::SetWindowFontScale(1.2f);
            ImGui::TextColored(ImVec4(0, 1, 0, 1), "Status: Receiving Data");
            ImGui::Separator();
            ImGui::Text("Time: %s", loc->timestamp.c_str());
            ImGui::Text("Latitude:  %.6f", loc->lat);
            ImGui::Text("Longitude: %.6f", loc->lon);
            ImGui::Text("Altitude:  %.2f m", loc->alt);
            

            float progress = (loc->alt / 500.0f); 
        }
        ImGui::End();

        ImGui::Render();
        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
}

int main() {
    static LocationInfo locationInfo;
    std::thread server_thread(run_server, &locationInfo);
    run_gui(&locationInfo); 

    server_thread.join();
    return 0;
}