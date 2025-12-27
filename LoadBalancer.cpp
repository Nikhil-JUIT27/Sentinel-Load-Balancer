#include "LoadBalancer.h"
#include <iostream>
#include <sstream>
#include <thread>
#include <chrono>
#include <cstring>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

// Buffer size for receiving data
constexpr size_t BUFFER_SIZE = 8192;
constexpr int HEALTH_CHECK_INTERVAL_SEC = 5;

LoadBalancer::LoadBalancer(int listen_port, const std::vector<BackendServer>& backends)
    : listen_port_(listen_port),
      server_socket_(-1),
      backends_(backends),
      current_backend_index_(0),
      running_(false) {
}

LoadBalancer::~LoadBalancer() {
    stop();
    if (server_socket_ >= 0) {
        close(server_socket_);
    }
}

void LoadBalancer::start() {
    running_ = true;
    
    logMessage("Sentinel", "Starting load balancer on port " + std::to_string(listen_port_) + "...");
    logMessage("Sentinel", "Managing " + std::to_string(backends_.size()) + " backend servers");
    
    // Setup the listening socket
    setupServerSocket();
    
    // Start health check thread in background
    std::thread health_thread([this]() {
        healthCheckLoop();
    });
    health_thread.detach();
    
    logMessage("Sentinel", "Load balancer ready. Press Ctrl+C to stop.");
    
    // Main loop: accept and handle connections
    acceptConnections();
}

void LoadBalancer::stop() {
    running_ = false;
}

void LoadBalancer::setupServerSocket() {
    // Create TCP socket
    server_socket_ = socket(AF_INET, SOCK_STREAM, 0);
    if (server_socket_ < 0) {
        throw std::runtime_error("Failed to create socket");
    }
    
    // Allow port reuse to avoid "Address already in use" errors
    int opt = 1;
    if (setsockopt(server_socket_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        close(server_socket_);
        throw std::runtime_error("Failed to set socket options");
    }
    
    // Setup server address structure
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;  // Listen on all interfaces
    server_addr.sin_port = htons(listen_port_);
    
    // Bind socket to port
    if (bind(server_socket_, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        close(server_socket_);
        throw std::runtime_error("Failed to bind to port " + std::to_string(listen_port_));
    }
    
    // Start listening for connections (backlog of 10)
    if (listen(server_socket_, 10) < 0) {
        close(server_socket_);
        throw std::runtime_error("Failed to listen on socket");
    }
}

void LoadBalancer::acceptConnections() {
    while (running_) {
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        
        // Accept incoming connection (blocking call)
        int client_socket = accept(server_socket_, 
                                   (struct sockaddr*)&client_addr, 
                                   &client_len);
        
        if (client_socket < 0) {
            if (running_) {
                logMessage("Error", "Failed to accept connection");
            }
            continue;
        }
        
        // Log client connection
        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, INET_ADDRSTRLEN);
        logMessage("Worker", "Client connected from " + std::string(client_ip) + 
                   ":" + std::to_string(ntohs(client_addr.sin_port)));
        
        // Handle each client in a separate thread
        std::thread worker([this, client_socket]() {
            handleClient(client_socket);
        });
        worker.detach();  // Detach thread to run independently
    }
}

void LoadBalancer::handleClient(int client_socket) {
    char buffer[BUFFER_SIZE];
    memset(buffer, 0, BUFFER_SIZE);
    
    // Receive HTTP request from client
    ssize_t bytes_received = recv(client_socket, buffer, BUFFER_SIZE - 1, 0);
    if (bytes_received <= 0) {
        logMessage("Worker", "Failed to receive data from client");
        close(client_socket);
        return;
    }
    
    std::string request(buffer, bytes_received);
    
    // Parse HTTP request line (Layer 7 operation)
    std::string method, path;
    parseHttpRequest(request, method, path);
    
    if (!method.empty() && !path.empty()) {
        logMessage("Worker", "Parsed HTTP: " + method + " " + path);
    }
    
    // Select a healthy backend server
    BackendServer* backend = selectBackend();
    if (!backend) {
        logMessage("Worker", "No healthy backends available");
        const char* error_response = 
            "HTTP/1.1 503 Service Unavailable\r\n"
            "Content-Type: text/plain\r\n"
            "Content-Length: 28\r\n"
            "\r\n"
            "No backends available\r\n";
        send(client_socket, error_response, strlen(error_response), 0);
        close(client_socket);
        return;
    }
    
    logMessage("Worker", "Forwarding to backend " + backend->host + ":" + 
               std::to_string(backend->port));
    
    // Connect to selected backend
    int backend_socket = connectToBackend(*backend);
    if (backend_socket < 0) {
        logMessage("Worker", "Failed to connect to backend");
        const char* error_response = 
            "HTTP/1.1 502 Bad Gateway\r\n"
            "Content-Type: text/plain\r\n"
            "Content-Length: 24\r\n"
            "\r\n"
            "Backend unreachable\r\n";
        send(client_socket, error_response, strlen(error_response), 0);
        close(client_socket);
        return;
    }
    
    // Forward request to backend
    if (!forwardRequest(backend_socket, request)) {
        logMessage("Worker", "Failed to forward request to backend");
        close(backend_socket);
        close(client_socket);
        return;
    }
    
    // Receive response from backend
    std::string response = receiveResponse(backend_socket);
    close(backend_socket);
    
    if (response.empty()) {
        logMessage("Worker", "No response from backend");
        close(client_socket);
        return;
    }
    
    logMessage("Worker", "Received " + std::to_string(response.size()) + 
               " bytes from backend");
    
    // Forward response back to client
    ssize_t sent = send(client_socket, response.c_str(), response.size(), 0);
    if (sent > 0) {
        logMessage("Worker", "Sent " + std::to_string(sent) + " bytes to client");
    }
    
    close(client_socket);
}

BackendServer* LoadBalancer::selectBackend() {
    std::lock_guard<std::mutex> lock(backends_mutex_);
    
    // Count healthy backends
    size_t healthy_count = 0;
    for (const auto& backend : backends_) {
        if (backend.healthy) {
            healthy_count++;
        }
    }
    
    if (healthy_count == 0) {
        return nullptr;
    }
    
    // Round-robin selection: find next healthy backend
    size_t attempts = 0;
    while (attempts < backends_.size()) {
        BackendServer& backend = backends_[current_backend_index_];
        current_backend_index_ = (current_backend_index_ + 1) % backends_.size();
        
        if (backend.healthy) {
            return &backend;
        }
        attempts++;
    }
    
    return nullptr;
}

int LoadBalancer::connectToBackend(const BackendServer& backend) {
    // Create socket for backend connection
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        return -1;
    }
    
    // Set connection timeout to avoid hanging
    struct timeval timeout;
    timeout.tv_sec = 2;
    timeout.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    
    // Setup backend address
    struct sockaddr_in backend_addr;
    memset(&backend_addr, 0, sizeof(backend_addr));
    backend_addr.sin_family = AF_INET;
    backend_addr.sin_port = htons(backend.port);
    
    // Convert IP address from string to binary
    if (inet_pton(AF_INET, backend.host.c_str(), &backend_addr.sin_addr) <= 0) {
        close(sock);
        return -1;
    }
    
    // Attempt connection
    if (connect(sock, (struct sockaddr*)&backend_addr, sizeof(backend_addr)) < 0) {
        close(sock);
        return -1;
    }
    
    return sock;
}

bool LoadBalancer::forwardRequest(int backend_socket, const std::string& request) {
    ssize_t sent = send(backend_socket, request.c_str(), request.size(), 0);
    return sent == static_cast<ssize_t>(request.size());
}

std::string LoadBalancer::receiveResponse(int backend_socket) {
    std::string response;
    char buffer[BUFFER_SIZE];
    
    // Keep receiving until connection closes or timeout
    while (true) {
        memset(buffer, 0, BUFFER_SIZE);
        ssize_t bytes = recv(backend_socket, buffer, BUFFER_SIZE - 1, 0);
        
        if (bytes <= 0) {
            break;  // Connection closed or error
        }
        
        response.append(buffer, bytes);
        
        // Simple heuristic: if we received less than buffer size, assume done
        if (bytes < BUFFER_SIZE - 1) {
            break;
        }
    }
    
    return response;
}

std::string LoadBalancer::parseHttpRequest(const std::string& request,
                                          std::string& method,
                                          std::string& path) {
    // HTTP request line format: METHOD PATH VERSION
    // Example: GET /index.html HTTP/1.1
    
    std::istringstream stream(request);
    std::string request_line;
    
    // Extract first line (request line)
    if (!std::getline(stream, request_line)) {
        return "";
    }
    
    // Remove carriage return if present
    if (!request_line.empty() && request_line.back() == '\r') {
        request_line.pop_back();
    }
    
    // Parse method and path
    std::istringstream line_stream(request_line);
    line_stream >> method >> path;
    
    return request_line;
}

void LoadBalancer::healthCheckLoop() {
    logMessage("Health Check", "Starting health check thread...");
    
    while (running_) {
        std::this_thread::sleep_for(std::chrono::seconds(HEALTH_CHECK_INTERVAL_SEC));
        
        std::lock_guard<std::mutex> lock(backends_mutex_);
        
        int healthy_count = 0;
        for (auto& backend : backends_) {
            bool previous_health = backend.healthy;
            backend.healthy = checkBackendHealth(backend);
            
            // Log health status changes
            if (previous_health != backend.healthy) {
                if (backend.healthy) {
                    logMessage("Health Check", "Backend " + backend.host + ":" + 
                              std::to_string(backend.port) + " is UP (recovered)");
                } else {
                    logMessage("Health Check", "Backend " + backend.host + ":" + 
                              std::to_string(backend.port) + " is DOWN");
                }
            }
            
            if (backend.healthy) {
                healthy_count++;
            }
        }
        
        logMessage("Health Check", std::to_string(healthy_count) + "/" + 
                  std::to_string(backends_.size()) + " backends healthy");
    }
}

bool LoadBalancer::checkBackendHealth(const BackendServer& backend) {
    // Attempt TCP connection to verify backend is reachable
    int sock = connectToBackend(backend);
    if (sock < 0) {
        return false;
    }
    close(sock);
    return true;
}

void LoadBalancer::logMessage(const std::string& prefix, const std::string& message) {
    // Thread-safe logging with timestamp
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()) % 1000;
    auto timer = std::chrono::system_clock::to_time_t(now);
    
    std::tm bt{};
    localtime_r(&timer, &bt);
    
    char time_buf[32];
    snprintf(time_buf, sizeof(time_buf), "%02d:%02d:%02d.%03ld",
             bt.tm_hour, bt.tm_min, bt.tm_sec, ms.count());
    
    std::cout << "[" << time_buf << "] [" << prefix << "] " << message << std::endl;
}
