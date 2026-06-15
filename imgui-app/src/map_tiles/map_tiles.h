#pragma once
#include "../common/types.h"

void StartTileWorker();
void StopTileWorker();
void TileWorkerFunction();

void RequestTile(int z, int x, int y);
void ClearTileCache();
void LimitTileCache(size_t max_size);

bool LoadPathFromJSON(const std::string& filename);

// В файл map_tiles.h
int lon2tile(double lon, int zoom);
int lat2tile(double lat, int zoom);
double tile2lon(int x, int zoom);
double tile2lat(int y, int zoom);
extern int mapZoom; // чтобы ui.cpp видел текущий зум