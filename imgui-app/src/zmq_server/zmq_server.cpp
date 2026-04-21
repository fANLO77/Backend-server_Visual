#include "zmq_server.h"
#include "../common/utils.h"
#include "../common/types.h"
#include "../database/database.h"
#include "../telemetry/telemetry.h"
#include <zmq.hpp>
#include <fstream>
#include <thread>
#include <chrono>

extern std::atomic<bool> running;
extern std::atomic<long long> last_packet_received_time;
extern std::atomic<int> total_packets_received;
extern std::vector<TelemetrySession*> all_sessions;
extern std::mutex global_sessions_mtx;

void StartZMQServer() {
    log_message("INFO", "Starting ZeroMQ server on tcp://0.0.0.0:5559");
    
    zmq::context_t context(1);
    zmq::socket_t socket(context, ZMQ_PULL);
    
    try {
        socket.bind("tcp://0.0.0.0:5559");
        log_message("INFO", "Server successfully bound to port 5559");
    } catch (const zmq::error_t& e) {
        log_message("ERROR", "Failed to bind: " + std::string(e.what()));
        return;
    }

    while (running.load()) {
        zmq::message_t msg;
        if (socket.recv(msg, zmq::recv_flags::dontwait)) {
            std::string data(static_cast<char*>(msg.data()), msg.size());
            
            last_packet_received_time = get_now_ms();
            int pkt_num = ++total_packets_received;
            
            log_message("INFO", "Packet #" + std::to_string(pkt_num) + 
                       " received (" + std::to_string(data.size()) + " bytes)");
            
            std::ofstream out("log.json", std::ios::app);
            out << data << std::endl;
            out.close();
            
            try {
                json j = json::parse(data);
                
                SaveTelemetryToDB(j);
                
                {
                    std::lock_guard<std::mutex> lock(global_sessions_mtx);
                    if (!all_sessions.empty()) {
                        ProcessPacketIntoSession(all_sessions[0], j);
                        log_message("INFO", "Packet #" + std::to_string(pkt_num) + " processed");
                    }
                }
                
            } catch (const json::parse_error& e) {
                log_message("ERROR", "JSON parse error: " + std::string(e.what()));
            } catch (const std::exception& e) {
                log_message("ERROR", "Processing error: " + std::string(e.what()));
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    
    log_message("INFO", "Server shutting down");
}

void StopZMQServer() {
    running = false;
}

bool IsServerRunning() {
    return running.load();
}

long long GetLastPacketTime() {
    return last_packet_received_time.load();
}

int GetTotalPacketsReceived() {
    return total_packets_received.load();
}