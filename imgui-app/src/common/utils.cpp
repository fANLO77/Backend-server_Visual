#include "utils.h"  
#include <iostream>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <cmath>
#include <filesystem>

long long get_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string get_timestamp() {
    auto t_c = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::stringstream ss;
    ss << std::put_time(std::localtime(&t_c), "%H:%M:%S");
    return ss.str();
}

void log_message(const std::string& level, const std::string& message) {
    std::cout << "[" << get_timestamp() << "] [" << level << "] " << message << std::endl;
}

double LonToTileX(double lon, int z) {
    return (lon + 180.0) / 360.0 * (1 << z);
}

double LatToTileY(double lat, int z) {
    double lat_rad = lat * M_PI / 180.0;
    double merc_n = std::log(std::tan(M_PI / 4.0 + lat_rad / 2.0));
    return (0.5 - merc_n / (2.0 * M_PI)) * (1 << z);
}

double TileXToLon(double tx, int z) {
    return tx / (1 << z) * 360.0 - 180.0;
}

double TileYToLat(double ty, int z) {
    double n = M_PI - 2.0 * M_PI * ty / (1 << z);
    return 180.0 / M_PI * std::atan(0.5 * (std::exp(n) - std::exp(-n)));
}

std::string TileID(int z, int x, int y) { 
    return std::to_string(z) + "/" + std::to_string(x) + "/" + std::to_string(y); 
}

std::string TilePath(int z, int x, int y) { 
    return (cacheDir / std::to_string(z) / std::to_string(x) / (std::to_string(y) + ".png")).string(); 
}

int CalcZoom(double w) {
    if (w > 90) return 4;
    if (w > 45) return 5;
    if (w > 22.5) return 6;
    if (w > 11.25) return 7;
    if (w > 5.625) return 8;
    if (w > 2.8125) return 9;
    if (w > 1.40625) return 10;
    if (w > 0.703125) return 11;
    if (w > 0.3515625) return 12;
    if (w > 0.17578125) return 13;
    if (w > 0.087890625) return 14;
    if (w > 0.0439453125) return 15;
    if (w > 0.02197265625) return 16;
    if (w > 0.010986328125) return 17;
    return 18;
}