#pragma once
#include <string>
#include "nlohmann/json.hpp"
#include <libpq-fe.h>

using json = nlohmann::json;

// Проверка подключения
bool CheckDatabaseConnection();

// Операции с БД
bool SaveTelemetryToDB(const json& packet);
bool LoadTelemetryFromDB();

// Хелпер для подключения
PGconn* CreateDBConnection();
void CloseDBConnection(PGconn* conn);