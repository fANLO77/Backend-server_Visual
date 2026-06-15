#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include "curl_wrapper.h"
#include "../common/utils.h"
#include "../common/types.h"
#include <fstream>
#include <mutex>


extern std::mutex cMutex;
extern std::map<std::string, TileTex> tileCache;
extern fs::path cacheDir;

size_t CurlWriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    auto* buffer = static_cast<std::vector<uint8_t>*>(userp);
    buffer->insert(buffer->end(), 
                   static_cast<uint8_t*>(contents), 
                   static_cast<uint8_t*>(contents) + size * nmemb);
    return size * nmemb;
}

bool LoadTileFromDisk(int z, int x, int y) {
    auto path = TilePath(z, x, y);
    if (!fs::exists(path)) return false;
    
    int w, h, ch;
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &ch, 4);
    if (!data) return false;

    std::lock_guard<std::mutex> lock(cMutex);
    auto& tile = tileCache[TileID(z, x, y)];
    
    tile.w = w; 
    tile.h = h;
    tile.rgbaBlob.assign(data, data + w * h * 4);
    tile.isLoaded = true;
    tile.isLoading = false;
    // tile.id остаётся 0 - будет создана в главном потоке
    
    stbi_image_free(data);
    return true;
}

bool DownloadAndSaveTile(int z, int x, int y) {
    std::string tid = TileID(z, x, y);
    std::string url = "https://tile.openstreetmap.org/" +
                      std::to_string(z) + "/" +
                      std::to_string(x) + "/" +
                      std::to_string(y) + ".png";
    std::vector<uint8_t> chunk;
    CURL* curl = curl_easy_init();
    if (!curl) return false;
    
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, CurlWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &chunk);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "SmartTracker/1.0");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    
    CURLcode res = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    
    if (res != CURLE_OK || chunk.empty()) {
        std::lock_guard<std::mutex> lock(cMutex);
        tileCache[tid].isLoading = false;
        return false;
    }
    
    fs::create_directories(fs::path(TilePath(z, x, y)).parent_path());
    std::ofstream f(TilePath(z, x, y), std::ios::binary);
    f.write(reinterpret_cast<char*>(chunk.data()), chunk.size());
    f.close();
    
    int w, h, ch;
    unsigned char* data = stbi_load_from_memory(chunk.data(), chunk.size(), &w, &h, &ch, 4);
    if (!data) {
        std::lock_guard<std::mutex> lock(cMutex);
        tileCache[tid].isLoading = false;
        return false;
    }
    
    // ✅ ИСПРАВЛЕНИЕ: Не создаём OpenGL текстуру в рабочем потоке!
    // Просто загружаем данные в rgbaBlob, текстура создастся в главном потоке
    {
        std::lock_guard<std::mutex> lock(cMutex);
        auto& tile = tileCache[tid];
        
        tile.w = w; 
        tile.h = h;
        tile.rgbaBlob.assign(data, data + w * h * 4);
        tile.isLoaded = true;
        tile.isLoading = false;
        // tile.id остаётся 0 - будет создана в главном потоке
    }
    stbi_image_free(data);
    return true;
}

void CurlGlobalInit() {
    curl_global_init(CURL_GLOBAL_ALL);
}

void CurlGlobalCleanup() {
    curl_global_cleanup();
}