#include <iostream>
#include <fstream>
#include <thread>
#include <mutex>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <vector>
#include <algorithm>  
#include <zmq.hpp>
#include <nlohmann/json.hpp>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>
#include "implot.h"  

using json = nlohmann::json;
struct LocationInfo {
    float lat = 0.0f;
    float lon = 0.0f;
    float alt = 0.0f;
    float accuracy = 0.0f;
    int cellCount = 0;
    long long currentTimeMs = 0;
    std::string timestamp = "No data";
    long long totalRxBytes = 0;
    long long totalTxBytes = 0;
    std::vector<std::string> cellDetails;
    std::mutex mtx;
    std::vector<float> lte_rsrp_history;
    std::vector<float> lte_rsrq_history;
    std::vector<float> gsm_dbm_history;
    std::vector<float> nr_ssrsrp_history;
    std::vector<float> nr_ssrsrq_history;
    std::vector<float> time_history;
    std::vector<float> lat_values;
    std::vector<float> lon_values;
};
std::string formatTimestamp(long long millis) {
    if (millis <= 0) return "No time";
    auto tp = std::chrono::time_point<std::chrono::system_clock>(std::chrono::milliseconds(millis));
    auto tt = std::chrono::system_clock::to_time_t(tp);
    std::tm local = *std::localtime(&tt);
    std::ostringstream oss;
    oss << std::put_time(&local, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}
void run_server(LocationInfo* loc) {
    zmq::context_t context(1);
    zmq::socket_t socket(context, zmq::socket_type::rep);
    try {
        socket.bind("tcp://*:5555");
        std::cout << "Server started on tcp://*:5555\n";
    } catch (const zmq::error_t& e) {
        std::cerr << "Bind error: " << e.what() << "\n";
        return;
    }
    auto program_start = std::chrono::steady_clock::now();
    while (true) {
        zmq::message_t request;
        if (!socket.recv(request, zmq::recv_flags::none)) continue;
        std::string msg(static_cast<char*>(request.data()), request.size());
        std::cout << "Received (" << msg.size() << " bytes): " << msg.substr(0, 200) << "...\n";
        try {
            auto j = json::parse(msg);
            std::cout << "JSON parsed OK\n";
            std::ofstream log("log.json", std::ios::app);
            if (log.is_open()) {
                log << j.dump(2) << "\n";
            }
            std::lock_guard<std::mutex> lock(loc->mtx);
            loc->cellDetails.clear();
            float current_time_sec = std::chrono::duration<float>(
                std::chrono::steady_clock::now() - program_start).count();
            if (j.contains("latitude")) {
                loc->lat = j.value("latitude", 0.0f);
                loc->lon = j.value("longitude", 0.0f);
                loc->alt = j.value("altitude", 0.0f);
                loc->accuracy = j.value("accuracy", 0.0f);
                loc->currentTimeMs = j.value("currentTime", 0LL);
                loc->totalRxBytes = j.value("totalRxBytes", 0LL);
                loc->totalTxBytes = j.value("totalTxBytes", 0LL);
                loc->timestamp = j.value("readableTime", formatTimestamp(loc->currentTimeMs));
                loc->lat_values.push_back(loc->lat);
                loc->lon_values.push_back(loc->lon);
                std::cout << "Location: lat=" << loc->lat << ", lon=" << loc->lon << "\n";
            }
            if (j.contains("cells") && j["cells"].is_array()) {
                loc->cellCount = static_cast<int>(j["cells"].size());
                std::cout << "Cells: " << loc->cellCount << "\n";
                loc->time_history.push_back(current_time_sec);
                for (const auto& cell : j["cells"]) {
                    if (!cell.contains("type")) continue;
                    std::string type = cell["type"].get<std::string>();
                    std::string detail = "Type: " + type + "\n";
                    if (type == "lte") {
                        float rsrp = cell.value("rsrp", -999.0f);
                        float rsrq = cell.value("rsrq", -999.0f);
                        if (rsrp > 0 || rsrp < -200) rsrp = -999.0f;
                        if (rsrq > 0 || rsrq < -50)  rsrq = -999.0f;
                        detail += "PCI: " + std::to_string(cell.value("pci", -1)) + ", ";
                        detail += "TAC: " + std::to_string(cell.value("tac", -1)) + ", ";
                        detail += "CI: " + std::to_string(cell.value("cellIdentity", -1)) + "\n";
                        detail += "EARFCN: " + std::to_string(cell.value("earfcn", -1)) + ", ";
                        detail += "MCC: " + cell.value<std::string>("mcc", "??") + ", ";
                        detail += "MNC: " + cell.value<std::string>("mnc", "??") + "\n";
                        detail += "RSRP: " + std::to_string(rsrp) + " dBm, ";
                        detail += "RSRQ: " + std::to_string(rsrq) + "\n";
                        detail += "Timing Advance: " + std::to_string(cell.value("timingAdvance", -1)) + "\n";
                        loc->lte_rsrp_history.push_back(rsrp);
                        loc->lte_rsrq_history.push_back(rsrq);
                        std::cout << "LTE added → RSRP: " << rsrp << ", RSRQ: " << rsrq << "\n";
                    } 
                    else if (type == "gsm") {
                        float dbm = cell.value("dbm", -999.0f);
                        if (dbm > 0 || dbm < -130) dbm = -999.0f;
                        detail += "LAC: " + std::to_string(cell.value("lac", -1)) + ", ";
                        detail += "CID: " + std::to_string(cell.value("cellIdentity", -1)) + "\n";
                        detail += "ARFCN: " + std::to_string(cell.value("arfcn", -1)) + ", ";
                        detail += "BSIC: " + std::to_string(cell.value("bsic", -1)) + "\n";
                        detail += "MCC: " + cell.value<std::string>("mcc", "??") + ", ";
                        detail += "MNC: " + cell.value<std::string>("mnc", "??") + "\n";
                        detail += "Level: " + std::to_string(dbm) + " dBm\n";
                        loc->gsm_dbm_history.push_back(dbm);
                        std::cout << "GSM added → dBm: " << dbm << "\n";
                    } 
                    else if (type == "nr") {
                        float ssrsrp = cell.value("ssRsrp", -999.0f);
                        float ssrsrq = cell.value("ssRsrq", -999.0f);
                        // if (ssrsrp > 0 || ssrsrp < -200) ssrsrp = -999.0f;
                        // if (ssrsrq > 0 || ssrsrq < -50)  ssrsrq = -999.0f;
                        detail += "PCI: " + std::to_string(cell.value("pci", -1)) + ", ";
                        detail += "TAC: " + std::to_string(cell.value("tac", -1)) + ", ";
                        detail += "NCI: " + std::to_string(cell.value("nci", 0LL)) + "\n";
                        detail += "NR-ARFCN: " + std::to_string(cell.value("nrArfcn", -1)) + "\n";
                        detail += "SS-RSRP: " + std::to_string(ssrsrp) + " dBm, ";
                        detail += "SS-RSRQ: " + std::to_string(ssrsrq) + "\n";

                        loc->nr_ssrsrp_history.push_back(ssrsrp);
                        loc->nr_ssrsrq_history.push_back(ssrsrq);
                        std::cout << "NR added → SS-RSRP: " << ssrsrp << ", SS-RSRQ: " << ssrsrq << "\n";
                    }
                    bool registered = cell.value("registered", false);
                    detail += "Registered: " + std::string(registered ? "Yes" : "No") + "\n";
                    loc->cellDetails.push_back(detail);
                }
                const size_t max_history = 1000;
                if (loc->time_history.size() > max_history) {
                    loc->time_history.erase(loc->time_history.begin());
                    loc->lte_rsrp_history.erase(loc->lte_rsrp_history.begin());
                    loc->lte_rsrq_history.erase(loc->lte_rsrq_history.begin());
                    loc->gsm_dbm_history.erase(loc->gsm_dbm_history.begin());
                    loc->nr_ssrsrp_history.erase(loc->nr_ssrsrp_history.begin());
                    loc->nr_ssrsrq_history.erase(loc->nr_ssrsrq_history.begin());
                }
            }
            socket.send(zmq::buffer("OK"), zmq::send_flags::none);
        } catch (const std::exception& e) {
            std::cerr << "JSON parse error: " << e.what() << "\n";
            socket.send(zmq::buffer("ERROR"), zmq::send_flags::none);
        }
    }
}
void run_gui(LocationInfo* loc) {
    if (!glfwInit()) return;
    GLFWwindow* window = glfwCreateWindow(1200, 900, "Smartphone GPS + Cell Monitor", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGui::Begin("Smartphone GPS + Cell Monitor", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        {
            std::lock_guard<std::mutex> lock(loc->mtx);
            ImGui::SetWindowFontScale(1.4f);
            ImGui::TextColored(ImVec4(0.1f, 0.9f, 0.1f, 1.0f), "Status: Receiving Data");
            ImGui::Separator();
            ImGui::Text("Time:   %s", loc->timestamp.c_str());
            ImGui::Text("Latitude:  %.6f", loc->lat);
            ImGui::Text("Longitude: %.6f", loc->lon);
            ImGui::Text("Altitude:  %.2f m", loc->alt);
            ImGui::TextColored(ImVec4(1.0f, 0.9f, 0.0f, 1.0f), "Accuracy: %.1f m", loc->accuracy);
            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.0f, 0.8f, 0.9f, 1.0f), "Cells detected: %d", loc->cellCount);
            for (size_t i = 0; i < loc->cellDetails.size(); ++i) {
                ImGui::Text("Cell tower %zu:", i + 1);
                ImGui::TextWrapped("%s", loc->cellDetails[i].c_str());
                ImGui::Separator();
            }
            ImGui::Separator();
            ImGui::Text("Total Rx: %lld bytes", loc->totalRxBytes);
            ImGui::Text("Total Tx: %lld bytes", loc->totalTxBytes);
        }
        ImGui::End();
        ImGui::Begin("Signal Strength Graphs");
        if (ImGui::Button("Clear Graphs")) {
            std::lock_guard<std::mutex> lock(loc->mtx);
            loc->time_history.clear();
            loc->lte_rsrp_history.clear();
            loc->lte_rsrq_history.clear();
            loc->gsm_dbm_history.clear();
            loc->nr_ssrsrp_history.clear();
            loc->nr_ssrsrq_history.clear();
            loc->lat_values.clear();
            loc->lon_values.clear();
            std::cout << "Graphs cleared\n";
        }
        if (ImPlot::BeginPlot("LTE RSRP/RSRQ", ImVec2(-1, 300))) {
            ImPlot::SetupAxes("Time (s)", "dBm");
            ImPlot::SetupAxisLimits(ImAxis_X1, 0, 300, ImPlotCond_Always);
            float y_min = -150.0f;
            float y_max = -30.0f;
            if (!loc->lte_rsrp_history.empty()) {
                auto min_rsrp = *std::min_element(loc->lte_rsrp_history.begin(), loc->lte_rsrp_history.end());
                auto max_rsrp = *std::max_element(loc->lte_rsrp_history.begin(), loc->lte_rsrp_history.end());
                y_min = std::min(y_min, min_rsrp - 10.0f);
                y_max = std::max(y_max, max_rsrp + 10.0f);
            }
            ImPlot::SetupAxisLimits(ImAxis_Y1, y_min, y_max, ImPlotCond_Always);

            if (!loc->lte_rsrp_history.empty()) {
                ImPlot::PlotLine("RSRP", loc->time_history.data(), loc->lte_rsrp_history.data(), 
                                 static_cast<int>(loc->lte_rsrp_history.size()));
            }
            if (!loc->lte_rsrq_history.empty()) {
                ImPlot::PlotLine("RSRQ", loc->time_history.data(), loc->lte_rsrq_history.data(), 
                                 static_cast<int>(loc->lte_rsrq_history.size()));
            }
            ImPlot::EndPlot();
        }
        if (ImPlot::BeginPlot("GSM Signal Level", ImVec2(-1, 200))) {
            ImPlot::SetupAxes("Time (s)", "dBm");
            ImPlot::SetupAxisLimits(ImAxis_X1, 0, 300, ImPlotCond_Always);
            float y_min = -120.0f;
            float y_max = -40.0f;
            if (!loc->gsm_dbm_history.empty()) {
                auto min_val = *std::min_element(loc->gsm_dbm_history.begin(), loc->gsm_dbm_history.end());
                auto max_val = *std::max_element(loc->gsm_dbm_history.begin(), loc->gsm_dbm_history.end());
                y_min = std::min(y_min, min_val - 10.0f);
                y_max = std::max(y_max, max_val + 10.0f);
            }
            ImPlot::SetupAxisLimits(ImAxis_Y1, y_min, y_max, ImPlotCond_Always);

            if (!loc->gsm_dbm_history.empty()) {
                ImPlot::PlotLine("dBm", loc->time_history.data(), loc->gsm_dbm_history.data(), 
                                 static_cast<int>(loc->gsm_dbm_history.size()));
            }
            ImPlot::EndPlot();
        }
        if (ImPlot::BeginPlot("NR SS-RSRP/SS-RSRQ", ImVec2(-1, 200))) {
            ImPlot::SetupAxes("Time (s)", "dBm");
            ImPlot::SetupAxisLimits(ImAxis_X1, 0, 300, ImPlotCond_Always);
            float y_min = -150.0f;
            float y_max = -30.0f;
            if (!loc->nr_ssrsrp_history.empty()) {
                auto min_val = *std::min_element(loc->nr_ssrsrp_history.begin(), loc->nr_ssrsrp_history.end());
                auto max_val = *std::max_element(loc->nr_ssrsrp_history.begin(), loc->nr_ssrsrp_history.end());
                y_min = std::min(y_min, min_val - 10.0f);
                y_max = std::max(y_max, max_val + 10.0f);
            }
            ImPlot::SetupAxisLimits(ImAxis_Y1, y_min, y_max, ImPlotCond_Always);
            if (!loc->nr_ssrsrp_history.empty()) {
                ImPlot::PlotLine("SS-RSRP", loc->time_history.data(), loc->nr_ssrsrp_history.data(), 
                                 static_cast<int>(loc->nr_ssrsrp_history.size()));
            }
            if (!loc->nr_ssrsrq_history.empty()) {
                ImPlot::PlotLine("SS-RSRQ", loc->time_history.data(), loc->nr_ssrsrq_history.data(), 
                                 static_cast<int>(loc->nr_ssrsrq_history.size()));
            }
            ImPlot::EndPlot();
        }
        if (ImPlot::BeginPlot("GPS Track", ImVec2(-1, 200))) {
            ImPlot::SetupAxes("Longitude", "Latitude");
            if (loc->lat != 0.0f && loc->lon != 0.0f) {
                ImPlot::SetupAxisLimits(ImAxis_X1, loc->lon - 0.05, loc->lon + 0.05, ImPlotCond_Always);
                ImPlot::SetupAxisLimits(ImAxis_Y1, loc->lat - 0.05, loc->lat + 0.05, ImPlotCond_Always);
            }
            if (!loc->lat_values.empty()) {
                ImPlot::PlotScatter("Position", loc->lon_values.data(), loc->lat_values.data(), 
                                    static_cast<int>(loc->lat_values.size()));
            }
            ImPlot::EndPlot();
        }
        ImGui::End();
        ImGui::Render();
        int w, h;
        glfwGetFramebufferSize(window, &w, &h);
        glViewport(0, 0, w, h);
        glClearColor(0.08f, 0.08f, 0.10f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
}
int main() {
    static LocationInfo info;
    std::thread server(run_server, &info);
    run_gui(&info);
    server.join();
    return 0;
}