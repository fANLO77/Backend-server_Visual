#pragma once
#include <vector>
#include <cstdint>
#include <curl/curl.h>

size_t CurlWriteCallback(void* contents, size_t size, size_t nmemb, void* userp);

bool LoadTileFromDisk(int z, int x, int y);
bool DownloadAndSaveTile(int z, int x, int y);

void CurlGlobalInit();
void CurlGlobalCleanup();