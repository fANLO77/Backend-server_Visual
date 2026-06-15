#include "telemetry.h"
#include "../common/utils.h"
#include <fstream>
#include <mutex>
#include <algorithm>  

extern std::vector<TelemetrySession*> all_sessions;
extern std::mutex global_sessions_mtx;

std::string GeneratePciName(const json& cell) {
    int pci = cell.value("pci", -1);
    return "PCI_" + std::to_string(pci);
}

void ProcessPacketIntoSession(TelemetrySession* s, const json& j) {
    std::lock_guard<std::mutex> lock(s->mtx);
    
    float lat = j.value("latitude", 0.0f);
    float lon = j.value("longitude", 0.0f);
    float alt = j.value("altitude", 0.0f);
    s->lat = lat;
    s->lon = lon;
    s->timestamp = j.value("readableTime", "N/A");
    
    {
        std::lock_guard<std::mutex> lk(s->latest_mtx);
        s->latest_data.lat = lat;
        s->latest_data.lon = lon;
        s->latest_data.alt = alt;
        s->latest_data.timestamp = s->timestamp;
        
        s->latest_data.total_rx_bytes = j.value("total_rx_bytes", 0LL);
        s->latest_data.total_tx_bytes = j.value("total_tx_bytes", 0LL);

        s->latest_data.cells.clear();
        if (j.contains("cells") && j["cells"].is_array()) {
            for (const auto& cell : j["cells"]) {
                CellSnapshot cs;
                cs.pci = cell.value("pci", -1);
                cs.cid = cell.value("cid", -1);
                cs.rsrp = cell.value("rsrp", -140.0f);
                cs.rsrq = cell.value("rsrq", -20.0f);
                cs.sinr = cell.value("sinr", 0.0f);
                cs.rssi = cell.value("rssi", -110.0f);
                cs.type = cell.value("type", "unknown");
                cs.accuracy = cell.value("accuracy", 0.0f);
                
                auto safe_parse_int = [](const json& c, const std::string& k, int def) {
                    if (!c.contains(k)) return def;
                    if (c[k].is_number()) return c[k].get<int>();
                    if (c[k].is_string()) { try { return std::stoi(c[k].get<std::string>()); } catch(...) {} }
                    return def;
                };
                cs.mcc = safe_parse_int(cell, "mcc", 0);
                cs.mnc = safe_parse_int(cell, "mnc", 0);

                s->latest_data.cells.push_back(cs);
            }
        }
    }

    long long cur_ms = j.value("currentTime", 0LL);
    if (s->start_time_ms == 0) {
        s->start_time_ms = (cur_ms > 0) ? cur_ms : get_now_ms();
        log_message("INFO", "Session start time: " + std::to_string(s->start_time_ms));
    }
    
    float t = (cur_ms > 0) ? 
              static_cast<float>(cur_ms - s->start_time_ms) / 1000.0f :
              static_cast<float>(get_now_ms() - s->start_time_ms) / 1000.0f;

    if (lat != 0.0f || lon != 0.0f) {
        s->lat_values.push_back(lat);
        s->lon_values.push_back(lon);
        s->time_points.push_back(t);
    }
    
    if (j.contains("cells") && j["cells"].is_array()) {
        for (const auto& cell : j["cells"]) {
            int pci = cell.value("pci", -1);
            if (pci < 0) continue;
            
            float rsrp = std::clamp(cell.value("rsrp", -140.0f), -150.0f, -20.0f);
            float rsrq = std::clamp(cell.value("rsrq", -20.0f), -30.0f, 0.0f);
            float sinr = std::clamp(cell.value("sinr", 0.0f), -10.0f, 40.0f);
            float rssi = std::clamp(cell.value("rssi", -110.0f), -120.0f, -50.0f);
            
            PciHistory* h = nullptr;
            for (auto& pci_hist : s->pci_data) {
                if (pci_hist.pci_value == pci) {
                    h = &pci_hist;
                    break;
                }
            }
            
            if (!h) {
                s->pci_data.push_back(PciHistory());
                h = &s->pci_data.back();
                h->pci_value = pci;
            }
            
            h->time_points.push_back(t);
            h->rsrp_points.push_back(rsrp);
            h->rsrq_points.push_back(rsrq);
            h->sinr_points.push_back(sinr);
            h->rssi_points.push_back(rssi);
            h->altitude_points.push_back(alt);
        }
    }
}

void TelemetrySession::clear() {
    std::lock_guard<std::mutex> lock(mtx);
    pci_data.clear();
    lat_values.clear();
    lon_values.clear();
    time_points.clear();
    start_time_ms = 0;
    // В конце clear()
    {
        std::lock_guard<std::mutex> lk(latest_mtx);
        latest_data.cells.clear();
        latest_data.lat = 0.0f; latest_data.lon = 0.0f; latest_data.alt = 0.0f;
        latest_data.timestamp = "No data";
        latest_data.total_rx_bytes = 0; 
        latest_data.total_tx_bytes = 0; 
    }
}

bool LoadTelemetryFromFile(const std::string& filename) {
    log_message("INFO", "Loading telemetry from " + filename);
    
    std::ifstream file(filename);
    if (!file.is_open()) {
        log_message("ERROR", "Cannot open telemetry file: " + filename);
        return false;
    }
    
    TelemetrySession* session = nullptr;
    {
        std::lock_guard<std::mutex> lock(global_sessions_mtx);
        session = new TelemetrySession();
        std::string fname = std::filesystem::path(filename).stem().string();
        session->name = "log.json Import (" + get_timestamp() + ")";
        all_sessions.push_back(session);
    }
    
    std::string line;
    int count = 0;
    while (std::getline(file, line)) {
        if (line.empty()) continue;
        try {
            ProcessPacketIntoSession(session, json::parse(line));
            count++;
        } catch (const std::exception& e) {
            log_message("WARNING", "Telemetry parse error: " + std::string(e.what()));
        }
    }
    
    log_message("INFO", "Loaded " + std::to_string(count) + " telemetry packets");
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
