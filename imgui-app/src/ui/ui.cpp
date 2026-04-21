#include "ui.h"
#include "../common/utils.h"
#include "../telemetry/telemetry.h"
#include "../map_tiles/map_tiles.h"
#include "../zmq_server/zmq_server.h"
#include "../database/database.h"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <mutex>
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

extern std::vector<TelemetrySession*> all_sessions;
extern std::mutex global_sessions_mtx;
extern std::mutex db_status_mtx;
extern bool db_connected_status_ui;

void RenderSessionPlots(TelemetrySession* s) {
    ImGui::Text("Last Sync: %s | Lat: %.6f, Lon: %.6f", 
                s->timestamp.c_str(), s->lat, s->lon);
    
    std::lock_guard<std::mutex> lock(s->mtx);
    
    int total_points = 0;
    for (const auto& [pci, h] : s->pci_data) {
        total_points += h.rsrp_points.size();
    }
    
    if (total_points == 0) {
        ImGui::TextColored(ImVec4(1,1,0,1), "No data received yet...");
        return;
    }
    
    if (ImPlot::BeginPlot("Signal Strength (RSRP)", ImVec2(-1, 300))) {
        ImPlot::SetupAxes("Time (s)", "RSRP (dBm)");
        ImPlot::SetupAxisLimits(ImAxis_Y1, -140, -40);
        
        float max_time = 60.0f;
        for (const auto& [pci, h] : s->pci_data) {
            if (!h.time_points.empty()) {
                max_time = std::max(max_time, h.time_points.back());
            }
        }
        ImPlot::SetupAxisLimits(ImAxis_X1, 0, max_time);
        
        bool has_data = false;
        for (const auto& [pci, h] : s->pci_data) {
            if (h.rsrp_points.size() > 1) {
                std::string label = "PCI " + std::to_string(pci);
                ImPlot::PlotLine(label.c_str(), 
                               h.time_points.data(), 
                               h.rsrp_points.data(), 
                               static_cast<int>(h.rsrp_points.size()));
                has_data = true;
            }
        }
        if (!has_data) ImPlot::PlotText("No valid RSRP data", 0, -90);
        ImPlot::EndPlot();
    }
    
    if (ImPlot::BeginPlot("Signal Quality (RSRQ)", ImVec2(-1, 250))) {
        ImPlot::SetupAxes("Time (s)", "RSRQ (dB)");
        ImPlot::SetupAxisLimits(ImAxis_Y1, -30, 0);
        
        float max_time = 60.0f;
        for (const auto& [pci, h] : s->pci_data) {
            if (!h.time_points.empty()) max_time = std::max(max_time, h.time_points.back());
        }
        ImPlot::SetupAxisLimits(ImAxis_X1, 0, max_time);
        
        bool has_data = false;
        for (const auto& [pci, h] : s->pci_data) {
            if (h.rsrq_points.size() > 1) {
                std::string label = "PCI " + std::to_string(pci) + " RSRQ";
                ImPlot::PlotLine(label.c_str(),
                               h.time_points.data(),
                               h.rsrq_points.data(),
                               static_cast<int>(h.rsrq_points.size()));
                has_data = true;
            }
        }
        if (!has_data) ImPlot::PlotText("No valid RSRQ data", 0, -15);
        ImPlot::EndPlot();
    }
    
    if (ImPlot::BeginPlot("Signal Quality (SINR)", ImVec2(-1, 250))) {
        ImPlot::SetupAxes("Time (s)", "SINR (dB)");
        ImPlot::SetupAxisLimits(ImAxis_Y1, -5, 40);
        
        float max_time = 60.0f;
        for (const auto& [pci, h] : s->pci_data) {
            if (!h.time_points.empty()) max_time = std::max(max_time, h.time_points.back());
        }
        ImPlot::SetupAxisLimits(ImAxis_X1, 0, max_time);
        
        bool has_data = false;
        for (const auto& [pci, h] : s->pci_data) {
            if (h.sinr_points.size() > 1) {
                std::string label = "PCI " + std::to_string(pci) + " SINR";
                ImPlot::PlotLine(label.c_str(),
                               h.time_points.data(),
                               h.sinr_points.data(),
                               static_cast<int>(h.sinr_points.size()));
                has_data = true;
            }
        }
        if (!has_data) ImPlot::PlotText("No valid SINR data", 0, 15);
        ImPlot::EndPlot();
    }
    
    if (ImPlot::BeginPlot("Movement Path", ImVec2(-1, 350), ImPlotFlags_NoLegend)) {
        ImPlot::SetupAxes("Longitude", "Latitude");
        
        if (!s->lat_values.empty() && !s->lon_values.empty()) {
            if (s->lat_values.size() > 1) {
                ImPlot::PushStyleColor(ImPlotCol_Line, ImVec4(0.2f, 0.6f, 1.0f, 1.0f));
                ImPlot::PlotLine("Path", 
                               s->lon_values.data(), 
                               s->lat_values.data(), 
                               static_cast<int>(s->lat_values.size()));
                ImPlot::PopStyleColor();
            }
            float cur_lon = s->lon_values.back();
            float cur_lat = s->lat_values.back();
            ImPlot::PushStyleColor(ImPlotCol_MarkerFill, ImVec4(1,0,0,1));
            ImPlot::PlotScatter("You", &cur_lon, &cur_lat, 1);
            ImPlot::PopStyleColor();
        } else {
            ImPlot::PushStyleColor(ImPlotCol_InlayText, ImVec4(1,1,0,1));
            ImPlot::PlotText("Waiting for GPS", 0, 0);
            ImPlot::PopStyleColor();
        }
        ImPlot::EndPlot();
    }
}

void RenderOSMMapContent() {
    if (ImGui::Button("Load Path")) {
        if (LoadPathFromJSON("log.json")) {
            log_message("INFO", "Path loaded. Points: " + std::to_string(pathPoints.size()));
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear")) { 
        pathPoints.clear(); 
        showPath = false; 
        pathLoaded = false; 
    }
    if (ImGui::Button("Force Reload Tiles")) {
        ClearTileCache();
        log_message("INFO", "Cache cleared, tiles will reload");
    }
    ImGui::SameLine(); 
    ImGui::Checkbox("Show Path", &showPath);
    if (pathLoaded) {
        ImGui::SameLine();
        ImGui::Text("| Points: %zu", pathPoints.size());
    }
    ImGui::Separator();
    
    if (ImPlot::BeginPlot("##OSM", ImVec2(-1, 700), ImPlotFlags_NoFrame)) {
        ImPlot::SetupAxes("Longitude", "Latitude", 
                         ImPlotAxisFlags_NoGridLines | ImPlotAxisFlags_NoDecorations,
                         ImPlotAxisFlags_NoGridLines | ImPlotAxisFlags_NoDecorations);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_X1, -180, 180);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_Y1, -85.0511, 85.0511);
        
        ImPlotRect lim = ImPlot::GetPlotLimits();
        if (lim.X.Min == 0 && lim.X.Max == 0) {
            double r = 0.01;
            ImPlot::SetupAxisLimits(ImAxis_X1, centerLon - r, centerLon + r, ImPlotCond_Once);
            ImPlot::SetupAxisLimits(ImAxis_Y1, centerLat - r, centerLat + r, ImPlotCond_Once);
            lim = ImPlot::GetPlotLimits();
        }

        int newZoom = CalcZoom(lim.X.Max - lim.X.Min);
        if (newZoom != mapZoom) {
            ClearTileCache();
            {
                std::lock_guard<std::mutex> qk(qMutex);
                while (!jobQueue.empty()) jobQueue.pop();
            }
            mapZoom = newZoom;
        }

        double mX1 = lim.X.Min, mX2 = lim.X.Max;
        double mY1 = lim.Y.Min, mY2 = lim.Y.Max;
        int minX = std::max(0, (int)std::floor(LonToTileX(mX1, mapZoom)));
        int maxX = std::min((1 << mapZoom) - 1, (int)std::floor(LonToTileX(mX2, mapZoom)));
        int minY = std::max(0, (int)std::floor(LatToTileY(mY2, mapZoom))); 
        int maxY = std::min((1 << mapZoom) - 1, (int)std::floor(LatToTileY(mY1, mapZoom))); 

        for (int x = minX; x <= maxX; ++x) {
            for (int y = minY; y <= maxY; ++y) {
                std::string tid = TileID(mapZoom, x, y);
                
                bool isLoaded, isLoading;
                GLuint texId;
                std::vector<uint8_t> blob;
                int w = 256, h = 256;
                
                {
                    std::lock_guard<std::mutex> lk(cMutex);
                    auto& t = tileCache[tid];
                    isLoaded = t.isLoaded;
                    isLoading = t.isLoading;
                    texId = t.id;
                    
                    if (!t.rgbaBlob.empty() && t.id == 0) {
                        blob = t.rgbaBlob;
                        w = t.w; h = t.h;
                        t.rgbaBlob.clear();
                    }
                }
                
                if (!isLoaded && !isLoading) {
                    RequestTile(mapZoom, x, y);
                    continue;
                }
                
                if (!blob.empty() && texId == 0) {
                    GLuint newId = 0;
                    glGenTextures(1, &newId);
                    if (newId != 0) {
                        glBindTexture(GL_TEXTURE_2D, newId);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, blob.data());
                        
                        if (glGetError() == GL_NO_ERROR) {
                            std::lock_guard<std::mutex> lk(cMutex);
                            tileCache[tid].id = newId;
                            tileCache[tid].isLoaded = true;
                            texId = newId;
                        } else {
                            glDeleteTextures(1, &newId);
                        }
                    }
                }
                
                if (texId > 0) {
                    double tX1 = TileXToLon(x, mapZoom);
                    double tX2 = TileXToLon(x + 1, mapZoom);
                    double tY2 = TileYToLat(y, mapZoom);
                    double tY1 = TileYToLat(y + 1, mapZoom);
                    ImPlot::PlotImage(("##t_" + tid).c_str(), 
                                     (ImTextureID)(intptr_t)texId, 
                                     ImPlotPoint{tX1, tY1}, 
                                     ImPlotPoint{tX2, tY2});
                } else if (isLoading) {
                    double tX1 = TileXToLon(x, mapZoom);
                    double tX2 = TileXToLon(x + 1, mapZoom);
                    double tY2 = TileYToLat(y, mapZoom);
                    double tY1 = TileYToLat(y + 1, mapZoom);
                    ImVec2 p1 = ImPlot::PlotToPixels({tX1, tY1});
                    ImVec2 p2 = ImPlot::PlotToPixels({tX2, tY2});
                    ImGui::GetWindowDrawList()->AddRectFilled(p1, p2, IM_COL32(40, 40, 40, 200));
                }
            }
        }
        
        if (showPath && !pathPoints.empty()) {
            std::vector<double> lats, lons;
            for (auto& p : pathPoints) { 
                lats.push_back(p.first); 
                lons.push_back(p.second); 
            }
            ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, 3.0f, 
                                      ImVec4(1, 0.3, 0.3, 1), 1.0f, 
                                      ImVec4(0, 0, 0, 0.5));
            ImPlot::PlotScatter("##path_points", lons.data(), lats.data(), static_cast<int>(lats.size()));
        }

        ImPlot::SetNextMarkerStyle(ImPlotMarker_Cross, 10.0f, 
                                  ImVec4(0, 1, 0, 1), 2.0f, 
                                  ImVec4(0, 0, 0, 0));
        ImPlot::PlotScatter("##current_pos", &centerLon, &centerLat, 1);
        ImPlot::EndPlot();
    }
    
    ImGui::Text("Zoom: %d | Center: %.6f, %.6f", mapZoom, centerLat, centerLon);
    {
        std::lock_guard<std::mutex> lk(cMutex);
        ImGui::Text("Cached: %zu tiles | Queue: %zu", tileCache.size(), jobQueue.size());
    }
    
    LimitTileCache(MAX_TILE_CACHE_SIZE);
}

void InitUI(GLFWwindow* window) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");
}

void CleanupUI() {
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
}

void RenderMainWindow(GLFWwindow* window) {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("MainControl", nullptr, ImGuiWindowFlags_NoDecoration);
    
    ImGui::SameLine(ImGui::GetWindowWidth() - 320);
    long long time_since_last = get_now_ms() - GetLastPacketTime();
    if (time_since_last < 5000) {
        ImGui::TextColored(ImVec4(0,1,0,1), "PHONE CONNECTED");
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0,1,0,1), "[Packets: %d]", GetTotalPacketsReceived());
    } else {
        ImGui::TextColored(ImVec4(1,0,0,1), "DISCONNECTED");
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1,0,0,1), "[Last: %llds ago]", time_since_last / 1000);
    }
    
    ImGui::SameLine();
    {
        std::lock_guard<std::mutex> lock(db_status_mtx);
        if (db_connected_status_ui) {
            ImGui::TextColored(ImVec4(0,1,0,1), "DB CONNECTED");
        } else {
            ImGui::TextColored(ImVec4(1,0.5,0,1), "DB OFFLINE");
        }
    }
    
    if (ImGui::BeginTabBar("MainTabs", ImGuiTabBarFlags_None)) {
        
        if (ImGui::BeginTabItem("Signal Graphs")) {
            if (ImGui::Button("LOAD FROM log.json")) LoadTelemetryFromFile("log.json");
            ImGui::SameLine();
            if (ImGui::Button("IMPORT FROM DATABASE")) LoadTelemetryFromDB();
            ImGui::SameLine();
            if (ImGui::Button("Clear LIVE")) {
                if (!all_sessions.empty()) {
                    all_sessions[0]->clear();
                    log_message("INFO", "LIVE session cleared");
                }
            }
            ImGui::Separator();
            
            if (ImGui::BeginTabBar("SessionTabs", ImGuiTabBarFlags_None)) {
                std::lock_guard<std::mutex> lock(global_sessions_mtx);
                for (auto* s : all_sessions) {
                    if (ImGui::BeginTabItem(s->name.c_str())) {
                        RenderSessionPlots(s);
                        ImGui::EndTabItem();
                    }
                }
                ImGui::EndTabBar();
            }
            ImGui::EndTabItem();
        }
        
        if (ImGui::BeginTabItem("OSM Map")) {
            RenderOSMMapContent();
            ImGui::EndTabItem();
        }
        
        ImGui::EndTabBar();
    }
    
    ImGui::End();
    ImGui::Render();
}