#include "map_tiles.h"
#include "../common/utils.h"
#include "../curl_wrapper/curl_wrapper.h"
#include <thread>
#include <mutex>
#include <queue>
#include <filesystem>
#include <fstream>
#include <GL/gl.h>

std::map<std::string, TileTex> tileCache;
std::queue<TileJob> jobQueue;
std::mutex qMutex, cMutex;
std::thread workerThread;
bool workerRun = false;
fs::path cacheDir = "tiles";           
double centerLat = 55.0292741, centerLon = 82.9177847;
int mapZoom = 15;
std::vector<std::pair<double,double>> pathPoints;
bool showPath = false, pathLoaded = false;

void TileWorkerFunction() {
    log_message("INFO", "Worker thread started");
    int processed = 0;
    
    while (workerRun) {
        TileJob job;
        bool hasJob = false;
        
        {
            std::lock_guard<std::mutex> lock(qMutex);
            if (!jobQueue.empty()) {
                job = jobQueue.front();
                jobQueue.pop();
                hasJob = true;
            }
        }
        
        if (!hasJob) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        
        std::string tid = TileID(job.z, job.x, job.y);
        processed++;
        
        {
            std::lock_guard<std::mutex> lock(cMutex);
            if (tileCache[tid].isLoaded) continue;
            tileCache[tid].isLoading = true;
        }
        
        bool success = false;
        if (fs::exists(TilePath(job.z, job.x, job.y))) {
            success = LoadTileFromDisk(job.z, job.x, job.y);
        }
        if (!success) {
            success = DownloadAndSaveTile(job.z, job.x, job.y);
        }
        if (!success) {
            std::lock_guard<std::mutex> lock(cMutex);
            tileCache[tid].isLoading = false;
            tileCache[tid].isLoaded = false;
        }
    }
    log_message("INFO", "Worker stopped. Total processed: " + std::to_string(processed));
}

void StartTileWorker() {
    workerRun = true;
    workerThread = std::thread(TileWorkerFunction);
}

void StopTileWorker() {
    workerRun = false;
    if (workerThread.joinable()) {
        workerThread.join();
    }
}

void RequestTile(int z, int x, int y) {
    std::string tid = TileID(z, x, y);
    
    {
        std::lock_guard<std::mutex> lock(cMutex);
        if (tileCache[tid].isLoaded || tileCache[tid].isLoading) {
            return;
        }
        tileCache[tid].isLoading = true;
    }
    
    TileJob job{tid, z, x, y};
    {
        std::lock_guard<std::mutex> lock(qMutex);
        jobQueue.push(job);
    }
}

void ClearTileCache() {
    std::lock_guard<std::mutex> lock(cMutex);
    for (auto& [id, tile] : tileCache) {
        if (tile.id) {
            glDeleteTextures(1, &tile.id);
            tile.id = 0;
        }
        tile.isLoaded = false;
        tile.isLoading = false;
    }
}

void LimitTileCache(size_t max_size) {
    std::lock_guard<std::mutex> lock(cMutex);
    if (tileCache.size() > max_size) {
        size_t to_remove = tileCache.size() - max_size + 50;
        auto it = tileCache.begin();
        for (size_t i = 0; i < to_remove && it != tileCache.end(); ) {
            if (it->second.id) {
                glDeleteTextures(1, &it->second.id);
                it->second.id = 0;
            }
            it = tileCache.erase(it);
        }
    }
}

bool LoadPathFromJSON(const std::string& filename) {
    std::ifstream file(filename);
    if (!file.is_open()) {
        log_message("ERROR", "Cannot open " + filename);
        return false;
    }
    
    pathPoints.clear();
    std::string line;
    
    while (std::getline(file, line)) {
        if (line.empty()) continue;
        try {
            json j = json::parse(line);
            if (j.contains("latitude") && j.contains("longitude")) {
                double lat = j["latitude"].get<double>();
                double lon = j["longitude"].get<double>();
                
                if (lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180) {
                    if (lat != 0.0 || lon != 0.0) {
                        pathPoints.emplace_back(lat, lon);
                    }
                }
            }
        } catch (const std::exception& e) {
            log_message("WARNING", "JSON parse error in path: " + std::string(e.what()));
        }
    }
    
    showPath = !pathPoints.empty();
    pathLoaded = true;
    return showPath;
}