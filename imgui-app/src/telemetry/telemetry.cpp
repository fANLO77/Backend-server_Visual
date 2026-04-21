#include "telemetry.h"
#include "../common/utils.h"
#include <fstream>
#include <mutex>
#include <algorithm>  

extern std::vector<TelemetrySession*> all_sessions;
extern std::mutex global_sessions_mtx;

void TelemetrySession::clear() {
    std::lock_guard<std::mutex> lock(mtx);
    pci_data.clear();
    lat_values.clear();
    lon_values.clear();
    start_time_ms = 0;
}

void ProcessPacketIntoSession(TelemetrySession* s, const json& j) {
    std::lock_guard<std::mutex> lock(s->mtx);
    
    float lat = j.value("latitude", 0.0f);
    float lon = j.value("longitude", 0.0f);
    s->lat = lat;
    s->lon = lon;
    s->timestamp = j.value("readableTime", "N/A");
    
    if (lat != 0.0f || lon != 0.0f) {
        s->lat_values.push_back(lat);
        s->lon_values.push_back(lon);
    }
    
    long long cur_ms = j.value("currentTime", 0LL);
    if (s->start_time_ms == 0) {
        s->start_time_ms = (cur_ms > 0) ? cur_ms : get_now_ms();
        log_message("INFO", "Session start time: " + std::to_string(s->start_time_ms));
    }
    
    float t = (cur_ms > 0) ? 
              static_cast<float>(cur_ms - s->start_time_ms) / 1000.0f :
              static_cast<float>(get_now_ms() - s->start_time_ms) / 1000.0f;
    
    if (j.contains("cells") && j["cells"].is_array()) {
        for (const auto& cell : j["cells"]) {
            int pci = cell.value("pci", -1);
            if (pci < 0) continue;
            
            float rsrp = std::clamp(cell.value("rsrp", -140.0f), -150.0f, -20.0f);
            float rsrq = std::clamp(cell.value("rsrq", -20.0f), -30.0f, 0.0f);
            float sinr = std::clamp(cell.value("sinr", 0.0f), -10.0f, 40.0f);
            
            auto& h = s->pci_data[pci];
            h.time_points.push_back(t);
            h.rsrp_points.push_back(rsrp);
            h.rsrq_points.push_back(rsrq);
            h.sinr_points.push_back(sinr);
        }
    }
}

bool LoadTelemetryFromFile(const std::string& filename) {
    log_message("INFO", "Loading from " + filename);
    
    std::ifstream file(filename);
    if (!file.is_open()) {
        log_message("ERROR", "Cannot open " + filename);
        return false;
    }
    
    TelemetrySession* session = new TelemetrySession();
    session->name = "File Log (" + get_timestamp() + ")";
    
    std::string line;
    int count = 0;
    while (std::getline(file, line)) {
        if (line.empty()) continue;
        try {
            ProcessPacketIntoSession(session, json::parse(line));
            count++;
        } catch (const std::exception& e) {
            log_message("WARNING", "Parse error: " + std::string(e.what()));
        }
    }
    
    {
        std::lock_guard<std::mutex> lock(global_sessions_mtx);
        all_sessions.push_back(session);
    }
    
    log_message("INFO", "Loaded " + std::to_string(count) + " packets from file");
    return true;
}

TelemetrySession* CreateSession(const std::string& name) {
    auto* s = new TelemetrySession();
    s->name = name;
    return s;
}

void DeleteSession(TelemetrySession* session) {
    if (session) delete session;
}

void ClearAllSessions() {
    std::lock_guard<std::mutex> lock(global_sessions_mtx);
    for (auto* s : all_sessions) {
        delete s;
    }
    all_sessions.clear();
}