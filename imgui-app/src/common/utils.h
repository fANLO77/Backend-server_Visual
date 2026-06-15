#pragma once
#include <string>
#include <cstddef> 
#include "types.h"  

long long get_now_ms();
std::string get_timestamp();
void log_message(const std::string& level, const std::string& message);

double LonToTileX(double lon, int z);
double LatToTileY(double lat, int z);
double TileXToLon(double tx, int z);
double TileYToLat(double ty, int z);
std::string TileID(int z, int x, int y);
std::string TilePath(int z, int x, int y); 
int CalcZoom(double width_degrees);