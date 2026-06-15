#pragma once
#include "../common/types.h"
#include "nlohmann/json.hpp"

using json = nlohmann::json;

std::string GeneratePciName(const json& cell);
void ProcessPacketIntoSession(TelemetrySession* session, const json& packet);

bool LoadTelemetryFromFile(const std::string& filename);

TelemetrySession* CreateSession(const std::string& name);
void DeleteSession(TelemetrySession* session);
void ClearAllSessions();
