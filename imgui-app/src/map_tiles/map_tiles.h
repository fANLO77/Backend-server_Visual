#pragma once
#include "../common/types.h"

void StartTileWorker();
void StopTileWorker();
void TileWorkerFunction();

void RequestTile(int z, int x, int y);
void ClearTileCache();
void LimitTileCache(size_t max_size);

bool LoadPathFromJSON(const std::string& filename);