#pragma once
#include <string>
#include <atomic>
#include <thread>
#include <mutex>
#include <vector>
#include <functional>
#include <cstdint>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <cstring>
#include <nlohmann/json.hpp>

class CtlServer {
public:
    struct Telemetry {
        uint64_t center_freq = 0;
        uint64_t vfo_freq = 0;
        std::string mode = "WFM";
        uint32_t bandwidth = 180000;
        float signal_dbfs = -100.0f;
        // RDS telemetry
        double rds_rate = 256.0;
        double rds_57khz_rms = 0.0;
        bool rds_carrier_locked = false;
        bool rds_sync_locked = false;
        int rds_valid_blocks = 0;
        int rds_crc_errors = 0;
        std::string rds_ps = "";
        std::string rds_rt = "";
        std::string rds_pty = "Unknown";
    };

    CtlServer(uint16_t port = 7356);
    ~CtlServer();

    void set_telemetry_provider(std::function<Telemetry()> provider);
    void set_command_handler(std::function<std::string(const std::string&)> handler);

    void start();
    void stop();

private:
    uint16_t port_;
    int server_fd_ = -1;
    std::atomic<bool> running_{false};
    std::thread server_thread_;
    std::mutex clients_mutex_;
    std::vector<int> client_fds_;

    std::function<Telemetry()> telemetry_provider_;
    std::function<std::string(const std::string&)> command_handler_;

    void run_server();
    void handle_client(int client_fd);
    std::string process_command(const std::string& cmd);
    void send_response(int client_fd, const std::string& response);
    std::string build_status_json(const Telemetry& t);
};