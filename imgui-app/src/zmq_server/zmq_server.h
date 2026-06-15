#pragma once
#include <cstddef> 
#include <atomic>

void StartZMQServer();
void StopZMQServer();
bool IsServerRunning();

long long GetLastPacketTime();
int GetTotalPacketsReceived();