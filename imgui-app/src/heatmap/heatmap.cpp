#include "heatmap.h"
#include <cmath>
#include <filesystem>
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace fs = std::filesystem;

static constexpr double HM_PI  = 3.141592653589793238462643383279502884;
static constexpr double HM_RAD = HM_PI / 180.0;

static double hm_x2lon(double x, int z) {
    return x / (double)(1 << z) * 360.0 - 180.0;
}
static double hm_y2lat(double y, int z) {
    const double n = HM_PI - 2.0 * HM_PI * y / (double)(1 << z);
    return (180.0 / HM_PI) * std::atan(0.5 * (std::exp(n) - std::exp(-n)));
}

HeatmapManager::HeatmapManager()
    : _pool(4) 
{}

HeatmapManager::~HeatmapManager() {
    for (auto& [key, id] : _textures) {
        if (id) glDeleteTextures(1, &id);
    }
}

void HeatmapManager::ClearCache() {
    _cacheVersion.fetch_add(1, std::memory_order_relaxed);

    for (auto& [key, id] : _textures) {
        if (id) glDeleteTextures(1, &id);
    }
    _textures.clear();
    while (!_textureQueue.empty()) _textureQueue.pop();
    _pendingKeys.clear();

    {
        std::lock_guard<std::mutex> lk(_readyMtx);
        _readyQueue.clear();
    }
}

size_t HeatmapManager::PendingCount() const {
    int active = _activeTasks.load(std::memory_order_relaxed);
    return active > 0 ? static_cast<size_t>(active) : 0u;
}

void HeatmapManager::FlushReady() {
    std::vector<ReadyTile> ready;
    {
        std::lock_guard<std::mutex> lk(_readyMtx);
        ready.swap(_readyQueue);
    }

    int curVer = _cacheVersion.load(std::memory_order_relaxed);

    for (auto& rt : ready) {
        _activeTasks.fetch_sub(1, std::memory_order_relaxed);
        _pendingKeys.erase(rt.key);

        if (rt.version != curVer) continue;

        if (rt.img.valid) {
            GLuint id = CreateGLTexture(rt.img);
            _textures[rt.key] = id;
            _textureQueue.push(rt.key);

            if (_textures.size() > MAX_TEXTURES) {
                TileKey old = _textureQueue.front();
                _textureQueue.pop();
                auto it = _textures.find(old);
                if (it != _textures.end()) {
                    glDeleteTextures(1, &it->second);
                    _textures.erase(it);
                }
            }
        } else {
            _textures[rt.key] = 0;
        }
    }
}

GLuint HeatmapManager::GetHeatmapTile(int z, int x, int y, HeatmapCriterion criterion, int pci,c onst std::vector<HeatPoint>& points_snapshot) {
    FlushReady();

    TileKey key = {z, x, y, static_cast<int>(criterion), pci};

    auto texIt = _textures.find(key);
    if (texIt != _textures.end()) return texIt->second;

    if (_pendingKeys.count(key)) return 0;

    if (points_snapshot.empty()) return 0;

    int ver = _cacheVersion.load(std::memory_order_relaxed);
    _pendingKeys[key] = ver;
    _activeTasks.fetch_add(1, std::memory_order_relaxed);

    _pool.Enqueue([this, z, x, y, criterion, pci, ver,
                   pts = points_snapshot]() mutable {
        HeatmapImage img = GenerateTile(z, x, y, criterion, pci, std::move(pts));
        std::lock_guard<std::mutex> lk(_readyMtx);
        _readyQueue.push_back({std::make_tuple(z, x, y,
                                               static_cast<int>(criterion), pci),
                               std::move(img), ver});
    });

    return 0;
}

void HeatmapManager::GetColorForValue(double value, HeatmapCriterion criterion, unsigned char& r, unsigned char& g, unsigned char& b, unsigned char& a) {
    double minVal, maxVal;
    switch (criterion) {
        case HeatmapCriterion::RSRP: minVal = -120.0; maxVal = -70.0;  break;
        case HeatmapCriterion::RSRQ: minVal = -20.0;  maxVal = -3.0;   break;
        case HeatmapCriterion::RSSI: minVal = -110.0; maxVal = -60.0;  break;
        case HeatmapCriterion::Altitude: minVal =  50.0;  maxVal =  300.0; break;
        default: minVal = -120.0; maxVal = -70.0;  break;
    }

    value = std::max(minVal, std::min(maxVal, value));
    double t = (value - minVal) / (maxVal - minVal);

    static const int C[5][3] = {
        {0,   0,   255},
        {0,   255, 255},
        {0,   255, 0  },
        {255, 255, 0  },
        {255, 0,   0  }
    };
    double s = t * 4.0;
    int idx = static_cast<int>(s);
    if (idx >= 4) { r = C[4][0]; g = C[4][1]; b = C[4][2]; a = 200; return; }
    double f = s - idx;
    r = (unsigned char)(C[idx][0] + f * (C[idx+1][0] - C[idx][0]));
    g = (unsigned char)(C[idx][1] + f * (C[idx+1][1] - C[idx][1]));
    b = (unsigned char)(C[idx][2] + f * (C[idx+1][2] - C[idx][2]));
    a = 200;
}

HeatmapManager::HeatmapImage HeatmapManager::GenerateTile(
    int z, int x, int y,
    HeatmapCriterion criterion,
    int pci,
    std::vector<HeatPoint> points)
{
    HeatmapImage result;

    std::string dirPath  = "heatmap/" + std::to_string(static_cast<int>(criterion)) +
                           "/pci_" + std::to_string(pci) +
                           "/" + std::to_string(z) +
                           "/" + std::to_string(x);
    std::string filepath = dirPath + "/" + std::to_string(y) + ".png";

    if (fs::exists(filepath)) {
        int w, h, c;
        unsigned char* data = stbi_load(filepath.c_str(), &w, &h, &c, 4);
        if (data) {
            result.pixels.assign(data, data + w * h * 4);
            stbi_image_free(data);
            result.valid = true;
            return result;
        }
    }

    double lon_min = hm_x2lon(x, z);
    double lon_max = hm_x2lon(x + 1, z);
    double lat_max = hm_y2lat(y, z);
    double lat_min = hm_y2lat(y + 1, z);

    double center_lat = (lat_min + lat_max) * 0.5;
    double lat_to_m = 111132.92;
    double lon_to_m = 111132.92 * std::cos(center_lat * HM_RAD);

    double tile_width_m = (lon_max - lon_min) * lon_to_m;
    double meters_per_pixel = tile_width_m / 256.0;
    double max_radius_m = std::max(40.0, 3.5 * meters_per_pixel);
    double min_radius_m = std::max(10.0, 1.0 * meters_per_pixel);
    double max_dist_sq = max_radius_m * max_radius_m;
    double min_dist_sq = min_radius_m * min_radius_m;

    double margin_lat = (max_radius_m / lat_to_m) * 1.5;
    double margin_lon = (max_radius_m / lon_to_m) * 1.5;

    struct LocalPt { double xm, ym, val; };
    std::vector<LocalPt> local;
    local.reserve(512);

    for (const auto& pt : points) {
        if (pt.lat < lat_min - margin_lat || pt.lat > lat_max + margin_lat) continue;
        if (pt.lon < lon_min - margin_lon || pt.lon > lon_max + margin_lon) continue;

        double val;
        switch (criterion) {
            case HeatmapCriterion::RSRP: val = pt.rsrp; break;
            case HeatmapCriterion::RSRQ: val = pt.rsrq; break;
            case HeatmapCriterion::RSSI: val = pt.rssi; break;
            case HeatmapCriterion::Altitude:
                val = pt.altitude;
                if (val < 50.0 || val > 300.0) continue;
                break;
            default: val = pt.rsrp; break;
        }

        double pt_xm = (pt.lon - lon_min) * lon_to_m;
        double pt_ym = (lat_max - pt.lat) * lat_to_m;
        local.push_back({pt_xm, pt_ym, val});
    }

    if (local.empty()) return result;

    result.pixels.resize(256 * 256 * 4, 0);
    bool hasData = false;

    for (int py = 0; py < 256; ++py) {
        double gly = y + (double)py / 256.0;
        double px_lat = hm_y2lat(gly, z);
        double py_m = (lat_max - px_lat) * lat_to_m;

        for (int px = 0; px < 256; ++px) {
            double glx = x + (double)px / 256.0;
            double px_lon = hm_x2lon(glx, z);
            double px_m = (px_lon - lon_min) * lon_to_m;

            double sw = 0.0, sv = 0.0;
            double min_dsq = max_dist_sq + 1.0;

            for (const auto& lp : local) {
                double dx = px_m - lp.xm;
                double dy = py_m - lp.ym;
                double dsq = dx*dx + dy*dy;
                if (dsq <= max_dist_sq) {
                    min_dsq = std::min(min_dsq, dsq);
                    double w = 1.0 / std::max(dsq, min_dist_sq);
                    sw += w;
                    sv += lp.val * w;
                }
            }

            if (sw > 0.0) {
                int idx = (py * 256 + px) * 4;
                unsigned char r, g, b, a;
                GetColorForValue(sv / sw, criterion, r, g, b, a);

                double md = std::sqrt(min_dsq);
                double af = std::max(0.0, 1.0 - md / max_radius_m);

                result.pixels[idx + 0] = r;
                result.pixels[idx + 1] = g;
                result.pixels[idx + 2] = b;
                result.pixels[idx + 3] = (unsigned char)(220.0 * af * af);
                hasData = true;
            }
        }
    }

    if (hasData) {
        fs::create_directories(dirPath);
        stbi_write_png(filepath.c_str(), 256, 256, 4,
                       result.pixels.data(), 256 * 4);
        result.valid = true;
    }
    return result;
}

GLuint HeatmapManager::CreateGLTexture(const HeatmapImage& img) {
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.pixels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return id;
}