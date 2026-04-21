#pragma once
#include <atomic>

void StartZMQServer();
void StopZMQServer();
bool IsServerRunning();

long long GetLastPacketTime();
int GetTotalPacketsReceived();