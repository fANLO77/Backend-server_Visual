#pragma once
#include "../common/types.h"
#include <GL/gl.h>
#include <tuple>
#include <map>
#include <future>
#include <vector>
#include <string>
#include <queue>
#include <mutex>
#include <thread>
#include <condition_variable>
#include <functional>
#include <atomic>

enum class HeatmapCriterion {
    RSRP = 0,
    RSRQ = 1,
    RSSI = 2,
    Altitude = 3
};

struct HeatPoint {
    float lat, lon;
    float rsrp, rsrq, rssi, altitude;
};

class ThreadPool {
public:
    explicit ThreadPool(size_t num_threads) {
        for (size_t i = 0; i < num_threads; ++i) {
            _workers.emplace_back([this] {
                while (true) {
                    std::function<void()> task;
                    {
                        std::unique_lock<std::mutex> lk(_mtx);
                        _cv.wait(lk, [this] { return _stop || !_tasks.empty(); });
                        if (_stop && _tasks.empty()) return;
                        task = std::move(_tasks.front());
                        _tasks.pop();
                    }
                    task();
                }
            });
        }
    }

    ~ThreadPool() {
        {
            std::lock_guard<std::mutex> lk(_mtx);
            _stop = true;
        }
        _cv.notify_all();
        for (auto& t : _workers) {
            if (t.joinable()) t.join();
        }
    }

    template<class F, class... Args>
    auto Enqueue(F&& f, Args&&... args) -> std::future<decltype(f(args...))> {
        using RetType = decltype(f(args...));
        auto task_ptr = std::make_shared<std::packaged_task<RetType()>>(
            std::bind(std::forward<F>(f), std::forward<Args>(args)...)
        );
        std::future<RetType> fut = task_ptr->get_future();
        {
            std::lock_guard<std::mutex> lk(_mtx);
            if (_stop) throw std::runtime_error("ThreadPool stopped");
            _tasks.push([task_ptr] { (*task_ptr)(); });
        }
        _cv.notify_one();
        return fut;
    }

    size_t QueueSize() const {
        std::lock_guard<std::mutex> lk(_mtx);
        return _tasks.size();
    }

private:
    std::vector<std::thread> _workers;
    std::queue<std::function<void()>> _tasks;
    mutable std::mutex  _mtx;
    std::condition_variable _cv;
    bool _stop = false;
};

class HeatmapManager {
public:
    HeatmapManager();
    ~HeatmapManager();

    GLuint GetHeatmapTile(int z, int x, int y, HeatmapCriterion criterion, int pci, const std::vector<HeatPoint>& points_snapshot);

    void ClearCache();

    size_t PendingCount() const;

private:
    using TileKey = std::tuple<int, int, int, int, int>; 

    struct HeatmapImage {
        std::vector<unsigned char> pixels; 
        bool valid = false;
    };

    std::atomic<int> _cacheVersion{0};

    std::map<TileKey, GLuint> _textures;
    std::queue<TileKey> _textureQueue;

    struct ReadyTile {
        TileKey key;
        HeatmapImage img;
        int version; 
    };
    std::mutex _readyMtx;
    std::vector<ReadyTile>  _readyQueue; 

    std::map<TileKey, int> _pendingKeys; 

    static const size_t MAX_TEXTURES = 400;

    ThreadPool _pool;

    std::atomic<int> _activeTasks{0};

    static HeatmapImage GenerateTile(int z, int x, int y, HeatmapCriterion criterion, int pci, std::vector<HeatPoint> points);

    static void GetColorForValue(double value, HeatmapCriterion criterion, unsigned char& r, unsigned char& g, unsigned char& b, unsigned char& a);

    GLuint CreateGLTexture(const HeatmapImage& img);

    void FlushReady();
};