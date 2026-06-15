#pragma once
#include <vector>
#include <map>
#include <mutex>
#include <atomic>
#include <string>
#include <queue>
#include <thread>          
#include <filesystem>
#include <GL/gl.h>
#include "nlohmann/json.hpp"

using json = nlohmann::json;
namespace fs = std::filesystem;

struct TileTex {
    GLuint id = 0;
    bool isLoading = false;
    bool isLoaded = false;
    std::vector<uint8_t> rgbaBlob;
    int w = 256, h = 256;
};

struct TileJob { 
    std::string id; 
    int z, x, y; 
};

struct PciHistory {
    int pci_value = -1;
    std::vector<float> time_points;
    std::vector<float> rsrp_points;
    std::vector<float> rsrq_points;
    std::vector<float> sinr_points;
    std::vector<float> rssi_points;
    std::vector<float> altitude_points;
};

struct CellSnapshot {
    int pci = -1, cid = -1;
    float rsrp = -140.0f, rsrq = -20.0f, sinr = 0.0f, rssi = -110.0f;
    int mcc = 0, mnc = 0;
    std::string type = "unknown";
    float accuracy = 0.0f;
};

struct LatestSnapshot {
    float lat = 0.0f, lon = 0.0f, alt = 0.0f;
    long long total_rx_bytes = 0, total_tx_bytes = 0;
    std::string timestamp = "No data";
    std::vector<CellSnapshot> cells;
};;

struct TelemetrySession {
    std::string name;
    float lat = 0.0f, lon = 0.0f;
    std::string timestamp = "No data";
    std::mutex mtx;
    std::vector<PciHistory> pci_data;
    std::vector<float> lat_values;
    std::vector<float> lon_values;
    std::vector<float> time_points; 
    long long start_time_ms = 0;
    mutable std::mutex latest_mtx;
    LatestSnapshot latest_data;
    
    void clear();  
};

struct Point {
    double lon, lat, value;
    Point(double l, double a, double v) : lon(l), lat(a), value(v) {}
};

extern std::vector<TelemetrySession*> all_sessions;
extern std::mutex global_sessions_mtx;

extern std::atomic<bool> db_connected_status;
extern std::atomic<bool> db_last_check_failed;
extern bool db_connected_status_ui;
extern std::mutex db_status_mtx;

extern std::atomic<bool> running;
extern std::atomic<long long> last_packet_received_time;
extern std::atomic<int> total_packets_received;

extern std::map<std::string, TileTex> tileCache;
extern std::queue<TileJob> jobQueue;
extern std::mutex qMutex, cMutex;
extern std::thread workerThread;     
extern bool workerRun;
extern fs::path cacheDir;             
extern double centerLat, centerLon;
extern int mapZoom;
extern std::vector<std::pair<double,double>> pathPoints;
extern bool showPath, pathLoaded;

constexpr size_t MAX_TILE_CACHE_SIZE = 2000;