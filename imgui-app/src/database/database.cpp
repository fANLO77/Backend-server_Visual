#include "database.h"
#include "../common/utils.h"
#include "../common/types.h"
#include "../telemetry/telemetry.h"
#include <mutex>

extern std::atomic<bool> db_connected_status;
extern bool db_connected_status_ui;
extern std::atomic<bool> db_last_check_failed;
extern std::mutex db_status_mtx;
extern std::vector<TelemetrySession*> all_sessions;
extern std::mutex global_sessions_mtx;

const std::string DB_CONN_STR = "dbname=postgres user=postgres password=password host=127.0.0.1 port=5433";

PGconn* CreateDBConnection() {
    return PQconnectdb(DB_CONN_STR.c_str());
}

void CloseDBConnection(PGconn* conn) {
    if (conn) PQfinish(conn);
}

bool CheckDatabaseConnection() {
    PGconn* conn = CreateDBConnection();
    bool ok = (PQstatus(conn) == CONNECTION_OK);
    
    if (ok) {
        log_message("INFO", "Database connection: OK");
    } else {
        log_message("ERROR", "Database connection FAILED: " + std::string(PQerrorMessage(conn)));
    }
    
    CloseDBConnection(conn);
    
    {
        std::lock_guard<std::mutex> lock(db_status_mtx);
        db_connected_status = ok;
        db_connected_status_ui = ok;
        db_last_check_failed = !ok;
    }
    return ok;
}

bool SaveTelemetryToDB(const json& j) {
    PGconn* conn = CreateDBConnection();
    if (PQstatus(conn) != CONNECTION_OK) {
        log_message("ERROR", "DB save failed: " + std::string(PQerrorMessage(conn)));
        CloseDBConnection(conn);
        return false;
    }

    float lat = j.value("latitude", 0.0f);
    float lon = j.value("longitude", 0.0f);
    std::string readable_time = j.value("readableTime", "");
    
    // Вставка в telemetry_logs
    std::string q_log = "INSERT INTO telemetry_logs (latitude, longitude, readable_time) "
                        "VALUES ($1, $2, $3) RETURNING id;";
    const char* log_params[3] = { 
        std::to_string(lat).c_str(), 
        std::to_string(lon).c_str(), 
        readable_time.c_str() 
    };
    
    PGresult* res = PQexecParams(conn, q_log.c_str(), 3, nullptr, log_params, nullptr, nullptr, 0);
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        log_message("ERROR", "Failed to insert log: " + std::string(PQerrorMessage(conn)));
        PQclear(res); CloseDBConnection(conn);
        return false;
    }
    
    int log_id = atoi(PQgetvalue(res, 0, 0));
    PQclear(res);

    // Вставка cell_data
    if (j.contains("cells") && j["cells"].is_array()) {
        std::string q_cell = "INSERT INTO cell_data (log_id, pci, rsrp, rsrq, rssi, sinr, type, mcc, mnc) "
                             "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9);";
        
        for (const auto& cell : j["cells"]) {
            const char* cell_params[9] = {
                std::to_string(log_id).c_str(),
                std::to_string(cell.value("pci", 0)).c_str(),
                std::to_string(cell.value("rsrp", -140.0f)).c_str(),
                std::to_string(cell.value("rsrq", -20.0f)).c_str(),
                std::to_string(cell.value("rssi", -140.0f)).c_str(),
                std::to_string(cell.value("sinr", 0.0f)).c_str(),
                cell.value("type", "unknown").c_str(),
                cell.value("mcc", "").c_str(),
                cell.value("mnc", "").c_str()
            };
            PGresult* res_cell = PQexecParams(conn, q_cell.c_str(), 9, nullptr, cell_params, nullptr, nullptr, 0);
            if (PQresultStatus(res_cell) != PGRES_COMMAND_OK) {
                log_message("WARNING", "Failed to insert cell: " + std::string(PQerrorMessage(conn)));
            }
            PQclear(res_cell);
        }
    }
    
    CloseDBConnection(conn);
    log_message("DEBUG", "Saved log_id=" + std::to_string(log_id) + " to DB");
    return true;
}

bool LoadTelemetryFromDB() {
    log_message("INFO", "Loading from database");
    
    if (!CheckDatabaseConnection()) {
        log_message("ERROR", "Cannot load from DB: connection failed");
        return false;
    }

    PGconn* conn = CreateDBConnection();
    if (PQstatus(conn) != CONNECTION_OK) {
        log_message("ERROR", "DB connection failed: " + std::string(PQerrorMessage(conn)));
        CloseDBConnection(conn);
        return false;
    }

    TelemetrySession* session = new TelemetrySession();
    session->name = "DB Import (" + get_timestamp() + ")";
    
    std::string query = "SELECT l.latitude, l.longitude, l.readable_time, c.pci, c.rsrp, "
                        "EXTRACT(EPOCH FROM l.readable_time)*1000 "
                        "FROM telemetry_logs l LEFT JOIN cell_data c ON l.id = c.log_id "
                        "ORDER BY l.id ASC;";
    
    PGresult* res = PQexec(conn, query.c_str());
    if (PQresultStatus(res) == PGRES_TUPLES_OK) {
        int count = PQntuples(res);
        for (int i = 0; i < count; i++) {
            json j;
            j["latitude"] = atof(PQgetvalue(res, i, 0));
            j["longitude"] = atof(PQgetvalue(res, i, 1));
            j["readableTime"] = PQgetvalue(res, i, 2);
            j["currentTime"] = atoll(PQgetvalue(res, i, 5));
            
            int pci = atoi(PQgetvalue(res, i, 3));
            if (pci != 0) {
                j["cells"] = json::array({{{"pci", pci}, {"rsrp", atof(PQgetvalue(res, i, 4))}}});
            }
            ProcessPacketIntoSession(session, j);
        }
        log_message("INFO", "Loaded " + std::to_string(count) + " records from DB");
    } else {
        log_message("ERROR", "DB query failed: " + std::string(PQerrorMessage(conn)));
    }
    
    {
        std::lock_guard<std::mutex> lock(global_sessions_mtx);
        all_sessions.push_back(session);
    }
    
    PQclear(res);
    CloseDBConnection(conn);
    
    {
        std::lock_guard<std::mutex> lock(db_status_mtx);
        db_connected_status = true;
        db_connected_status_ui = true;
        db_last_check_failed = false;
    }
    
    log_message("INFO", "Database session loaded successfully");
    return true;
}