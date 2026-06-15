#include "map_tiles.h"
#include "../common/utils.h"
#include "../curl_wrapper/curl_wrapper.h"
#include <thread>
#include <cmath>
#include <set>
#include <mutex>
#include <queue>
#include <filesystem>
#include <fstream>
#include <GL/gl.h>
#include <stb_image.h>
#include "../common/types.h"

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

int lon2tile(double lon, int zoom) {
    return static_cast<int>(std::floor((lon + 180.0) / 360.0 * std::pow(2.0, zoom)));
}

int lat2tile(double lat, int zoom) {
    return static_cast<int>(std::floor((1.0 - std::log(std::tan(lat * M_PI / 180.0) + 1.0 / std::cos(lat * M_PI / 180.0)) / M_PI) / 2.0 * std::pow(2.0, zoom)));
}

double tile2lon(int x, int zoom) {
    return x / std::pow(2.0, zoom) * 360.0 - 180.0;
}

double tile2lat(int y, int zoom) {
    double n = M_PI - 2.0 * M_PI * y / std::pow(2.0, zoom);
    return 180.0 / M_PI * std::atan(0.5 * (std::exp(n) - std::exp(-n)));
}

// Вспомогательная функция для загрузки PNG в OpenGL текстуру
GLuint LoadPNGAsTexture(const std::string& path) {
    int width, height, channels;
    unsigned char* data = stbi_load(path.c_str(), &width, &height, &channels, 4);
    if (!data) return 0;
    
    GLuint texID;
    glGenTextures(1, &texID);
    glBindTexture(GL_TEXTURE_2D, texID);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    
    stbi_image_free(data);
    
    // ✅ ВАЖНО: Отвязываем текстуру, чтобы не ломать состояние ImPlot/ImGui
    glBindTexture(GL_TEXTURE_2D, 0);
    
    return texID;
}

void TileWorkerFunction() {
    log_message("INFO", "Worker thread started");
    int processed = 0;
    
    while (workerRun) {
        // === Обработка тайлов ===
        TileJob tileJob;
        bool hasTileJob = false;
        {
            std::lock_guard<std::mutex> lock(qMutex);
            if (!jobQueue.empty()) {
                tileJob = jobQueue.front();
                jobQueue.pop();
                hasTileJob = true;
            }
        }
        
        if (!hasTileJob) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        
        std::string tid = TileID(tileJob.z, tileJob.x, tileJob.y);
        processed++;
        
        {
            std::lock_guard<std::mutex> lock(cMutex);
            if (tileCache[tid].isLoaded) continue;
            tileCache[tid].isLoading = true;
        }
        
        bool success = false;
        if (fs::exists(TilePath(tileJob.z, tileJob.x, tileJob.y))) {
            success = LoadTileFromDisk(tileJob.z, tileJob.x, tileJob.y);
        }
        if (!success) {
            success = DownloadAndSaveTile(tileJob.z, tileJob.x, tileJob.y);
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