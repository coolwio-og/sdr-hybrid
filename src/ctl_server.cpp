#include "ctl_server.hpp"
#include <iostream>
#include <sstream>
#include <algorithm>

CtlServer::CtlServer(uint16_t port) : port_(port) {}

CtlServer::~CtlServer() {
    stop();
}

void CtlServer::set_telemetry_provider(std::function<Telemetry()> provider) {
    telemetry_provider_ = std::move(provider);
}

void CtlServer::set_command_handler(std::function<std::string(const std::string&)> handler) {
    command_handler_ = std::move(handler);
}

void CtlServer::start() {
    if (running_.load()) return;
    
    server_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd_ < 0) {
        std::cerr << "[CTL] Failed to create socket: " << strerror(errno) << "\n";
        return;
    }
    
    int opt = 1;
    setsockopt(server_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // 127.0.0.1 only
    addr.sin_port = htons(port_);
    
    if (bind(server_fd_, (sockaddr*)&addr, sizeof(addr)) < 0) {
        std::cerr << "[CTL] Failed to bind to port " << port_ << ": " << strerror(errno) << "\n";
        close(server_fd_);
        server_fd_ = -1;
        return;
    }
    
    if (listen(server_fd_, 5) < 0) {
        std::cerr << "[CTL] Failed to listen: " << strerror(errno) << "\n";
        close(server_fd_);
        server_fd_ = -1;
        return;
    }
    
    running_.store(true);
    server_thread_ = std::thread(&CtlServer::run_server, this);
    std::cout << "[CTL] Control server listening on 127.0.0.1:" << port_ << "\n" << std::flush;
}

void CtlServer::stop() {
    running_.store(false);
    
    // Close all client connections
    {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        for (int fd : client_fds_) {
            close(fd);
        }
        client_fds_.clear();
    }
    
    // Close server socket to unblock accept()
    if (server_fd_ >= 0) {
        close(server_fd_);
        server_fd_ = -1;
    }
    
    if (server_thread_.joinable()) {
        server_thread_.join();
    }
    
    std::cout << "[CTL] Control server stopped\n";
}

void CtlServer::run_server() {
    while (running_.load()) {
        sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);
        
        int client_fd = accept(server_fd_, (sockaddr*)&client_addr, &client_len);
        if (client_fd < 0) {
            if (running_.load()) {
                std::cerr << "[CTL] Accept failed\n";
            }
            continue;
        }
        
        {
            std::lock_guard<std::mutex> lock(clients_mutex_);
            client_fds_.push_back(client_fd);
        }
        
        std::thread(&CtlServer::handle_client, this, client_fd).detach();
    }
}

void CtlServer::handle_client(int client_fd) {
    char buffer[4096];
    std::string partial;
    
    while (running_.load()) {
        ssize_t bytes = recv(client_fd, buffer, sizeof(buffer) - 1, 0);
        if (bytes <= 0) break;
        
        buffer[bytes] = '\0';
        partial += buffer;
        
        // Process complete lines
        size_t pos;
        while ((pos = partial.find('\n')) != std::string::npos) {
            std::string line = partial.substr(0, pos);
            partial.erase(0, pos + 1);
            
            // Trim leading/trailing whitespace only (preserve internal spaces for args)
            size_t start = line.find_first_not_of(" \t\r\n");
            size_t end = line.find_last_not_of(" \t\r\n");
            if (start == std::string::npos) continue;
            line = line.substr(start, end - start + 1);
            if (line.empty()) continue;
            
            std::string response = process_command(line);
            send_response(client_fd, response + "\n");
        }
    }
    
    close(client_fd);
    
    {
        std::lock_guard<std::mutex> lock(clients_mutex_);
        auto it = std::find(client_fds_.begin(), client_fds_.end(), client_fd);
        if (it != client_fds_.end()) client_fds_.erase(it);
    }
}

std::string CtlServer::process_command(const std::string& cmd) {
    std::istringstream iss(cmd);
    std::string cmd_name;
    iss >> cmd_name;
    
    if (cmd_name.empty()) {
        return "ERROR: Empty command\n";
    }
    
    std::string upper_cmd = cmd_name;
    std::transform(upper_cmd.begin(), upper_cmd.end(), upper_cmd.begin(), ::toupper);
    
    if (upper_cmd == "GET_STATUS") {
        if (telemetry_provider_) {
            Telemetry t = telemetry_provider_();
            return build_status_json(t);
        }
        return "ERROR: No telemetry provider\n";
    }
    
    if (command_handler_) {
        return command_handler_(cmd) + "\n";
    }
    
    return "ERROR: Unknown command\n";
}

std::string CtlServer::build_status_json(const Telemetry& t) {
    nlohmann::json j;
    j["center_freq"] = t.center_freq;
    j["vfo_freq"] = t.vfo_freq;
    j["mode"] = t.mode;
    j["bandwidth"] = t.bandwidth;
    j["signal_dbfs"] = t.signal_dbfs;
    j["rds_rate"] = t.rds_rate;
    j["rds_57khz_rms"] = t.rds_57khz_rms;
    j["rds_carrier_locked"] = t.rds_carrier_locked;
    j["rds_sync_locked"] = t.rds_sync_locked;
    j["rds_valid_blocks"] = t.rds_valid_blocks;
    j["rds_crc_errors"] = t.rds_crc_errors;
    j["rds_ps"] = t.rds_ps;
    j["rds_rt"] = t.rds_rt;
    j["rds_pty"] = t.rds_pty;
    
    return j.dump();
}

void CtlServer::send_response(int client_fd, const std::string& response) {
    send(client_fd, response.c_str(), response.size(), MSG_NOSIGNAL);
}