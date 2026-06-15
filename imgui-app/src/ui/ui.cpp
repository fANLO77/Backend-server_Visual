#include "ui.h"
#include "../common/utils.h"
#include "../telemetry/telemetry.h"
#include "../map_tiles/map_tiles.h"
#include "../zmq_server/zmq_server.h"
#include "../database/database.h"
#include "../heatmap/heatmap.h"
#include "../zmq_server/zmq_server.h"
#include <chrono>
#include <iostream>
#include <GLFW/glfw3.h>
#include <GL/gl.h>
#include <algorithm>
#include <mutex>
#include <cstdint>
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

extern std::vector<TelemetrySession*> all_sessions;
extern std::mutex global_sessions_mtx;
extern std::mutex db_status_mtx;
extern bool db_connected_status_ui;
static std::atomic<bool> db_manual_op_running(false);

extern double centerLat;
extern double centerLon;
extern int mapZoom;
extern bool showPath;
extern bool pathLoaded;
extern std::vector<std::pair<double, double>> pathPoints;
extern std::mutex qMutex;
extern std::mutex cMutex;
extern std::queue<TileJob> jobQueue;
extern std::map<std::string, TileTex> tileCache;

static HeatmapManager g_heatmapManager;

// ─── Вспомогательная функция: собрать HeatPoint-ы из сессии ──────────────────
// Ключевое исправление: координаты (lat/lon) хранятся в session->lat_values,
// а сигнал — в pci_hist.rsrp_points. Они НЕ синхронны по индексу!
// Поэтому сохраняем lat/lon прямо в PciHistory через time_points-сопоставление,
// или — проще — используем отдельный вектор HeatPoint, который заполняется
// в ProcessPacketIntoSession синхронно.
//
// Пока этого нет, используем безопасный вариант:
// берём time_points из pci_hist и ищем ближайший индекс в session->time_points.
// Это O(N*M), но вызывается только при нажатии Generate — не каждый кадр.
static std::vector<HeatPoint> BuildHeatPoints(TelemetrySession* s,
                                               const std::vector<int>& target_pcis) {
    std::vector<HeatPoint> out;
    if (!s) return out;

    // Блокируем сессию только на время чтения
    std::lock_guard<std::mutex> lk(s->mtx);

    if (s->lat_values.empty() || s->time_points.empty()) return out;

    out.reserve(2048);

    for (int target_pci : target_pcis) {
        for (const auto& pci_hist : s->pci_data) {
            if (pci_hist.pci_value != target_pci) continue;

            size_t sig_count = pci_hist.rsrp_points.size();
            if (sig_count == 0) continue;

            // Для каждой точки сигнала находим ближайшую по времени координату
            for (size_t si = 0; si < sig_count; ++si) {
                if (si >= pci_hist.time_points.size()) break;
                float sig_t = pci_hist.time_points[si];

                // Бинарный поиск ближайшего времени в session->time_points
                // (они отсортированы по возрастанию)
                const auto& tp = s->time_points;
                if (tp.empty()) continue;

                // lower_bound по значению sig_t
                size_t lo = 0, hi = tp.size() - 1;
                while (lo < hi) {
                    size_t mid = (lo + hi) / 2;
                    if (tp[mid] < sig_t) lo = mid + 1;
                    else                  hi = mid;
                }
                // lo — ближайший индекс, проверяем соседа
                size_t coord_idx = lo;
                if (lo > 0 && std::fabs(tp[lo-1] - sig_t) < std::fabs(tp[lo] - sig_t))
                    coord_idx = lo - 1;

                if (coord_idx >= s->lat_values.size()) continue;
                float lat = s->lat_values[coord_idx];
                float lon = s->lon_values[coord_idx];
                if (lat == 0.0f && lon == 0.0f) continue;

                HeatPoint pt;
                pt.lat  = lat;
                pt.lon  = lon;
                pt.rsrp = pci_hist.rsrp_points[si];
                pt.rsrq = (si < pci_hist.rsrq_points.size())    ? pci_hist.rsrq_points[si]    : -20.0f;
                pt.rssi = (si < pci_hist.rssi_points.size())    ? pci_hist.rssi_points[si]    : -110.0f;
                pt.altitude = (si < pci_hist.altitude_points.size()) ? pci_hist.altitude_points[si] : 0.0f;
                out.push_back(pt);
            }
        }
    }
    return out;
}

static void PlotLineWithGapHandling(const char* label, 
                                    const std::vector<float>& times, 
                                    const std::vector<float>& values, 
                                    float max_gap_sec = 2000.0f) {
    if (!label || times.empty() || values.size() != times.size()) return;
    
    size_t seg_start = 0;
    for (size_t i = 1; i < times.size(); ++i) {
        // Если разрыв > порога — заканчиваем текущий сегмент
        if (times[i] - times[i-1] > max_gap_sec) {
            int count = static_cast<int>(i - seg_start);
            if (count > 1) {
                // ✅ Всегда передаём label (ImPlot сам объединяет одинаковые имена в легенде)
                ImPlot::PlotLine(label, &times[seg_start], &values[seg_start], count);
            }
            seg_start = i; // начинаем новый сегмент
        }
    }
    // Рисуем последний сегмент
    int count = static_cast<int>(times.size() - seg_start);
    if (count > 1) {
        ImPlot::PlotLine(label, &times[seg_start], &values[seg_start], count);
    }
}

static void RenderLiveSessionInfo(TelemetrySession* s) {
    if (!s) return;

    ImGui::TextColored(ImVec4(1,1,0,1), "Connection Status");
    
    // Статус БД
    ImGui::Text("Database: %s", db_connected_status_ui ? "Connected" : "Disconnected");
    
    // Статус телефона (ZMQ). Если последний пакет был < 5 сек назад = подключен
    long long now_ms = get_now_ms();
    long long last_pkt = GetLastPacketTime();
    bool phone_connected = (last_pkt > 0 && (now_ms - last_pkt) < 5000);
    ImGui::Text("Phone (ZMQ): %s", phone_connected ? "Connected" : "Disconnected");
    ImGui::Text("Total Packets: %d", GetTotalPacketsReceived());
    ImGui::Separator();

    // Данные последнего пакета
    ImGui::TextColored(ImVec4(1,1,0,1), "Latest Telemetry Data");
    std::lock_guard<std::mutex> lk(s->latest_mtx);
    ImGui::Text("Lat: %.6f | Lon: %.6f | Alt: %.1f m", s->latest_data.lat, s->latest_data.lon, s->latest_data.alt);
    ImGui::Text("Time: %s", s->latest_data.timestamp.c_str());
    ImGui::Text("Total RX: %lld bytes | Total TX: %lld bytes", 
                s->latest_data.total_rx_bytes, s->latest_data.total_tx_bytes);
    ImGui::Separator();

    if (s->latest_data.cells.empty()) {
        ImGui::TextColored(ImVec4(1,0.5,0,1), "Waiting for cell data...");
        return;
    }

    // Таблица PCI
    ImGui::TextColored(ImVec4(0,1,0,1), "Cell Data (%zu PCI)", s->latest_data.cells.size());
    if (ImGui::BeginTable("LivePCI", 11, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX)) {
        ImGui::TableSetupColumn("PCI"); ImGui::TableSetupColumn("CID"); ImGui::TableSetupColumn("Type");
        ImGui::TableSetupColumn("MCC"); ImGui::TableSetupColumn("MNC"); ImGui::TableSetupColumn("RSRP");
        ImGui::TableSetupColumn("RSRQ"); ImGui::TableSetupColumn("SINR"); ImGui::TableSetupColumn("RSSI");
        ImGui::TableSetupColumn("Acc"); ImGui::TableSetupColumn("Status");
        ImGui::TableHeadersRow();

        for (const auto& cell : s->latest_data.cells) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::Text("%d", cell.pci);
            ImGui::TableNextColumn(); ImGui::Text("%d", cell.cid);
            ImGui::TableNextColumn(); ImGui::Text("%s", cell.type.c_str());
            ImGui::TableNextColumn(); ImGui::Text("%d", cell.mcc);
            ImGui::TableNextColumn(); ImGui::Text("%d", cell.mnc);
            ImGui::TableNextColumn(); ImGui::Text("%.1f", cell.rsrp);
            ImGui::TableNextColumn(); ImGui::Text("%.1f", cell.rsrq);
            ImGui::TableNextColumn(); ImGui::Text("%.1f", cell.sinr);
            ImGui::TableNextColumn(); ImGui::Text("%.1f", cell.rssi);
            ImGui::TableNextColumn(); ImGui::Text("%.1f m", cell.accuracy);
            ImGui::TableNextColumn(); ImGui::TextColored(ImVec4(0,1,0,1), "Active");
        }
        ImGui::EndTable();
    }
}

void RenderSessionPlots(TelemetrySession* s) {
    ImGui::Text("Last Sync: %s | Lat: %.6f, Lon: %.6f",
                s->timestamp.c_str(), s->lat, s->lon);

    std::lock_guard<std::mutex> lock(s->mtx);

    int total_points = 0;
    for (const auto& h : s->pci_data) total_points += (int)h.rsrp_points.size();

    if (total_points == 0) {
        ImGui::TextColored(ImVec4(1,1,0,1), "No data received yet...");
        return;
    }

    if (ImPlot::BeginPlot("Signal Strength (RSRP)", ImVec2(-1, 300))) {
        ImPlot::SetupAxes("Time (s)", "RSRP (dBm)");
        ImPlot::SetupAxisLimits(ImAxis_Y1, -140, -40);
        float max_time = 60.0f;
        for (const auto& h : s->pci_data)
            if (!h.time_points.empty()) max_time = std::max(max_time, h.time_points.back());
        ImPlot::SetupAxisLimits(ImAxis_X1, 0, max_time);
        bool has = false;
        for (const auto& h : s->pci_data) {
            if (h.rsrp_points.size() > 1) {
                std::string lbl = "PCI_" + std::to_string(h.pci_value);
                // ImPlot::PlotLine(lbl.c_str(), h.time_points.data(), h.rsrp_points.data(), (int)h.rsrp_points.size());
                PlotLineWithGapHandling(lbl.c_str(), h.time_points, h.rsrp_points, 2000.0f);
                has = true;
            }
        }
        if (!has) ImPlot::PlotText("No valid RSRP data", 0, -90);
        ImPlot::EndPlot();
    }

    if (ImPlot::BeginPlot("Signal Quality (RSRQ)", ImVec2(-1, 250))) {
        ImPlot::SetupAxes("Time (s)", "RSRQ (dB)");
        ImPlot::SetupAxisLimits(ImAxis_Y1, -30, 0);
        float max_time = 60.0f;
        for (const auto& h : s->pci_data)
            if (!h.time_points.empty()) max_time = std::max(max_time, h.time_points.back());
        ImPlot::SetupAxisLimits(ImAxis_X1, 0, max_time);
        bool has = false;
        for (const auto& h : s->pci_data) {
            if (h.rsrq_points.size() > 1) {
                std::string lbl = "PCI_" + std::to_string(h.pci_value);
                // ImPlot::PlotLine(lbl.c_str(), h.time_points.data(), h.rsrq_points.data(), (int)h.rsrq_points.size());
                PlotLineWithGapHandling(lbl.c_str(), h.time_points, h.rsrq_points, 2000.0f);
                has = true;
            }
        }
        if (!has) ImPlot::PlotText("No valid RSRQ data", 0, -15);
        ImPlot::EndPlot();
    }


    if (ImPlot::BeginPlot("Movement Path", ImVec2(-1, 350), ImPlotFlags_NoLegend)) {
        ImPlot::SetupAxes("Longitude", "Latitude");
        if (!s->lat_values.empty()) {
            if (s->lat_values.size() > 1) {
                ImPlot::PushStyleColor(ImPlotCol_Line, ImVec4(0.2f, 0.6f, 1.0f, 1.0f));
                ImPlot::PlotLine("Path", s->lon_values.data(), s->lat_values.data(),
                                 (int)s->lat_values.size());
                ImPlot::PopStyleColor();
            }
            float cx = s->lon_values.back(), cy = s->lat_values.back();
            ImPlot::PushStyleColor(ImPlotCol_MarkerFill, ImVec4(1,0,0,1));
            ImPlot::PlotScatter("You", &cx, &cy, 1);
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
    // ─── Кнопки управления путём ─────────────────────────────────────────────
    if (ImGui::Button("Load Path")) {
        if (LoadPathFromJSON("log.json")) {
            log_message("INFO", "Path loaded. Points: " + std::to_string(pathPoints.size()));
            LoadTelemetryFromFile("log.json");
            if (!pathPoints.empty()) {
                centerLat = pathPoints[0].first;
                centerLon = pathPoints[0].second;
                mapZoom = 15;
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear")) {
        pathPoints.clear(); showPath = false; pathLoaded = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Force Reload Tiles")) {
        std::lock_guard<std::mutex> lk(cMutex);
        tileCache.clear();
    }
    ImGui::Separator();

    static int  heatmap_criterion = 0;
    static int  selected_pci_idx = 0;
    static bool heatmap_active  = false;  
    static bool heatmap_all_pci = false;
    static std::vector<HeatPoint> heatmap_points;
    static int  pci_for_cache = 0;       

    ImGui::TextColored(ImVec4(1, 1, 0, 1), "Heatmap Controls");

    const char* crit_names[] = { "RSRP (dBm)", "RSRQ (dB)", "RSSI (dBm)", "Altitude (m)" };
    ImGui::SetNextItemWidth(160);
    if (ImGui::Combo("Criterion##hm", &heatmap_criterion, crit_names, 4)) {
        g_heatmapManager.ClearCache();
        if (heatmap_active) {
           
        }
    }

    std::vector<int> pci_list;
    TelemetrySession* active_session = nullptr;
    {
        std::lock_guard<std::mutex> lk(global_sessions_mtx);
        for (auto* sess : all_sessions) {
            if (!sess) continue;
            if (!active_session) active_session = sess; 
            std::lock_guard<std::mutex> slk(sess->mtx);
            if (!sess->pci_data.empty()) {
                active_session = sess; 
                for (const auto& h : sess->pci_data) pci_list.push_back(h.pci_value);
            }
        }
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    if (!pci_list.empty()) {
        static std::vector<std::string> pci_strs;
        if (pci_strs.size() != pci_list.size()) {
            pci_strs.clear();
            for (int p : pci_list) pci_strs.push_back("PCI " + std::to_string(p));
        }
        if (selected_pci_idx >= (int)pci_strs.size()) selected_pci_idx = 0;
        std::vector<const char*> cs;
        for (auto& s : pci_strs) cs.push_back(s.c_str());
        ImGui::Combo("PCI##sel", &selected_pci_idx, cs.data(), (int)cs.size());
    } else {
        ImGui::TextColored(ImVec4(1,0,0,1), "No PCI data");
    }

    ImGui::SameLine();
    if (ImGui::Button("Generate##one", ImVec2(100, 0))) {
        g_heatmapManager.ClearCache();
        heatmap_all_pci = false;
        heatmap_active  = true;

        std::vector<int> targets;
        if (!pci_list.empty() && selected_pci_idx < (int)pci_list.size())
            targets.push_back(pci_list[selected_pci_idx]);
        else if (!pci_list.empty())
            targets.push_back(pci_list[0]);

        heatmap_points = BuildHeatPoints(active_session, targets);
        pci_for_cache  = targets.empty() ? 0 : targets[0];
        log_message("INFO", "Heatmap generate: " + std::to_string(heatmap_points.size()) + " pts");
    }

    ImGui::SameLine();
        if (ImGui::Button("Gen All PCI##all", ImVec2(110, 0))) {
        g_heatmapManager.ClearCache();
        heatmap_all_pci = true;
        heatmap_active  = true;

        std::vector<int> targets;
        for (int p : pci_list) if (p != 0) targets.push_back(p);

        heatmap_points = BuildHeatPoints(active_session, targets);
        pci_for_cache = -1;
        log_message("INFO", "Heatmap All PCI: " + std::to_string(heatmap_points.size()) + " pts");
    }

    ImGui::SameLine();
    if (ImGui::Button("Clear HM##clr", ImVec2(80, 0))) {
        g_heatmapManager.ClearCache();
        heatmap_active = false;
        heatmap_points.clear();
    }

    size_t pending = g_heatmapManager.PendingCount();
    if (heatmap_active) {
        if (pending > 0)
            ImGui::TextColored(ImVec4(0,1,1,1), "Generating: %zu tiles...", pending);
        else if (!heatmap_points.empty())
            ImGui::TextColored(ImVec4(0,1,0,1), "Done (%zu points)", heatmap_points.size());
        else
            ImGui::TextColored(ImVec4(1,0.5f,0,1), "No data for heatmap");
    }

    if (heatmap_active) {
        const char* minL = "", *midL = "", *maxL = "", *title = "";
        if      (heatmap_criterion == 0) { title="RSRP(dBm)"; minL="-120"; midL="-95"; maxL="-70"; }
        else if (heatmap_criterion == 1) { title="RSRQ(dB)";  minL="-20";  midL="-11"; maxL="-3";  }
        else if (heatmap_criterion == 2) { title="RSSI(dBm)"; minL="-110"; midL="-85"; maxL="-60"; }
        else                             { title="Alt(m)";    minL="50";   midL="175"; maxL="300"; }

        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::Text("%s", title);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = 160.0f, h = 12.0f;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilledMultiColor(
            {p.x,          p.y}, {p.x+w*0.25f, p.y+h},
            IM_COL32(0,0,255,255),   IM_COL32(0,255,255,255),
            IM_COL32(0,255,255,255), IM_COL32(0,0,255,255));
        dl->AddRectFilledMultiColor(
            {p.x+w*0.25f,  p.y}, {p.x+w*0.5f,  p.y+h},
            IM_COL32(0,255,255,255), IM_COL32(0,255,0,255),
            IM_COL32(0,255,0,255),   IM_COL32(0,255,255,255));
        dl->AddRectFilledMultiColor(
            {p.x+w*0.5f,   p.y}, {p.x+w*0.75f, p.y+h},
            IM_COL32(0,255,0,255),   IM_COL32(255,255,0,255),
            IM_COL32(255,255,0,255), IM_COL32(0,255,0,255));
        dl->AddRectFilledMultiColor(
            {p.x+w*0.75f,  p.y}, {p.x+w,        p.y+h},
            IM_COL32(255,255,0,255), IM_COL32(255,0,0,255),
            IM_COL32(255,0,0,255),   IM_COL32(255,255,0,255));
        ImGui::Dummy({w, h+2});
        ImGui::Text("%s", minL);
        ImGui::SameLine(w/2 - ImGui::CalcTextSize(midL).x/2); ImGui::Text("%s", midL);
        ImGui::SameLine(w - ImGui::CalcTextSize(maxL).x + 4); ImGui::Text("%s", maxL);
        ImGui::EndGroup();
    }

    ImGui::Separator();
    ImGui::Checkbox("Show Path", &showPath);
    if (pathLoaded) { ImGui::SameLine(); ImGui::Text("| Points: %zu", pathPoints.size()); }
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
            ImPlot::SetupAxisLimits(ImAxis_X1, centerLon-r, centerLon+r, ImPlotCond_Once);
            ImPlot::SetupAxisLimits(ImAxis_Y1, centerLat-r, centerLat+r, ImPlotCond_Once);
            lim = ImPlot::GetPlotLimits();
        }

        int newZoom = CalcZoom(lim.X.Max - lim.X.Min);
        if (newZoom != mapZoom && newZoom >= 0 && newZoom <= 19) {
            std::lock_guard<std::mutex> qk(qMutex);
            while (!jobQueue.empty()) jobQueue.pop();
            mapZoom = newZoom;
        }

        int minX = std::max(0,               (int)std::floor(LonToTileX(lim.X.Min, mapZoom)));
        int maxX = std::min((1<<mapZoom)-1,   (int)std::floor(LonToTileX(lim.X.Max, mapZoom)));
        int minY = std::max(0,               (int)std::floor(LatToTileY(lim.Y.Max,  mapZoom)));
        int maxY = std::min((1<<mapZoom)-1,   (int)std::floor(LatToTileY(lim.Y.Min,  mapZoom)));

        for (int tx = minX; tx <= maxX; ++tx) {
            for (int ty = minY; ty <= maxY; ++ty) {
                std::string tid = TileID(mapZoom, tx, ty);
                bool isLoaded = false;
                GLuint texId  = 0;
                {
                    std::lock_guard<std::mutex> lk(cMutex);
                    auto it = tileCache.find(tid);
                    if (it != tileCache.end()) {
                        isLoaded = it->second.isLoaded;
                        texId    = it->second.id;
                    }
                }
                if (!isLoaded) { RequestTile(mapZoom, tx, ty); continue; }

                if (texId == 0 && isLoaded) {
                    std::lock_guard<std::mutex> lk(cMutex);
                    auto it = tileCache.find(tid);
                    if (it != tileCache.end() && !it->second.rgbaBlob.empty()) {
                        glGenTextures(1, &texId);
                        glBindTexture(GL_TEXTURE_2D, texId);
                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0,
                                     GL_RGBA, GL_UNSIGNED_BYTE, it->second.rgbaBlob.data());
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                        glBindTexture(GL_TEXTURE_2D, 0);
                        it->second.id = texId;
                    }
                }
                if (texId > 0) {
                    double x1 = TileXToLon(tx,   mapZoom), x2 = TileXToLon(tx+1, mapZoom);
                    double y1 = TileYToLat(ty+1, mapZoom), y2 = TileYToLat(ty,   mapZoom);
                    ImPlot::PlotImage(("##t_"+tid).c_str(), (ImTextureID)(intptr_t)texId,
                                      ImPlotPoint(x1,y1), ImPlotPoint(x2,y2));
                }
            }
        }

        // ── HEATMAP тайлы ────────────────────────────────────────────────────
        if (heatmap_active && !heatmap_points.empty()) {
            HeatmapCriterion crit = static_cast<HeatmapCriterion>(heatmap_criterion);

            for (int tx = minX; tx <= maxX; ++tx) {
                for (int ty = minY; ty <= maxY; ++ty) {
                    GLuint htex = g_heatmapManager.GetHeatmapTile(
                        mapZoom, tx, ty, crit, pci_for_cache, heatmap_points);

                    if (htex > 0) {
                        double x1 = TileXToLon(tx,   mapZoom), x2 = TileXToLon(tx+1, mapZoom);
                        double y1 = TileYToLat(ty+1, mapZoom), y2 = TileYToLat(ty,   mapZoom);
                        std::string hid = "##h_" + std::to_string(pci_for_cache) + "_" +
                                          std::to_string(mapZoom) + "_" +
                                          std::to_string(tx) + "_" + std::to_string(ty);
                        ImPlot::PlotImage(hid.c_str(), (ImTextureID)(intptr_t)htex,
                                          ImPlotPoint(x1,y1), ImPlotPoint(x2,y2));
                    }
                }
            }
        }

        // ── Путь ─────────────────────────────────────────────────────────────
        if (showPath && !pathPoints.empty()) {
            std::vector<double> lats, lons;
            lats.reserve(pathPoints.size());
            lons.reserve(pathPoints.size());
            for (auto& p : pathPoints) { lats.push_back(p.first); lons.push_back(p.second); }
            ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, 3.0f, ImVec4(1,0.3f,0.3f,1), 1.0f);
            ImPlot::PlotScatter("##path_pts", lons.data(), lats.data(), (int)lats.size());
        }
        ImPlot::SetNextMarkerStyle(ImPlotMarker_Cross, 10.0f, ImVec4(0,1,0,1), 2.0f);
        ImPlot::PlotScatter("##cur_pos", &centerLon, &centerLat, 1);
        ImPlot::EndPlot();
    }

    ImGui::Text("Zoom: %d | Center: %.6f, %.6f", mapZoom, centerLat, centerLon);
    {
        std::lock_guard<std::mutex> lk(cMutex);
        ImGui::Text("OSM tiles: %zu | queue: %zu | heatmap pending: %zu",
                    tileCache.size(), jobQueue.size(), g_heatmapManager.PendingCount());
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
    (void)window;
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    ImGui::SetNextWindowPos(ImVec2(0,0));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("MainControl", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize);

    if (ImGui::BeginTabBar("MainTabs")) {
        if (ImGui::BeginTabItem("Signal Graphs")) {
            if (ImGui::Button("LOAD FROM log.json")) LoadTelemetryFromFile("log.json");
            if (ImGui::BeginTabBar("SessionTabs")) {
                std::lock_guard<std::mutex> lock(global_sessions_mtx);
                for (auto* s : all_sessions) {
                    if (ImGui::BeginTabItem(s->name.c_str())) {
                        // Если это LIVE сессия -> показываем инфо-панель, иначе -> графики
                        if (s->name.find("LIVE") != std::string::npos) {
                            RenderLiveSessionInfo(s);
                        } else {
                            RenderSessionPlots(s);
                        }
                        ImGui::EndTabItem();
                    }
                }
                ImGui::EndTabBar();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("OSM Map")) {
            ImGui::BeginChild("MapContent", ImVec2(0,-80), true);
            RenderOSMMapContent();
            ImGui::EndChild();
            ImGui::Separator();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
    ImGui::Render();
}