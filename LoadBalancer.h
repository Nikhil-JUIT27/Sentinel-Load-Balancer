#ifndef LOAD_BALANCER_H
#define LOAD_BALANCER_H

#include <string>
#include <vector>
#include <mutex>
#include <atomic>

// Represents a single backend server with health status
struct BackendServer {
    std::string host;
    int port;
    bool healthy;
    
    BackendServer(const std::string& h, int p) 
        : host(h), port(p), healthy(true) {}
};

// Main load balancer class handling HTTP traffic distribution
class LoadBalancer {
public:
    // Constructor: sets up load balancer with port and backend list
    LoadBalancer(int listen_port, const std::vector<BackendServer>& backends);
    
    // Destructor: cleanup resources
    ~LoadBalancer();
    
    // Main entry point - starts the load balancer
    void start();
    
    // Stop the load balancer gracefully
    void stop();

private:
    // Network setup
    int listen_port_;
    int server_socket_;
    
    // Backend management
    std::vector<BackendServer> backends_;
    size_t current_backend_index_;
    
    // Thread synchronization
    std::mutex backends_mutex_;
    std::atomic<bool> running_;
    
    // Internal methods
    void setupServerSocket();
    void acceptConnections();
    void handleClient(int client_socket);
    void healthCheckLoop();
    
    // Backend selection and management
    BackendServer* selectBackend();
    bool checkBackendHealth(const BackendServer& backend);
    
    // HTTP handling
    std::string parseHttpRequest(const std::string& request, 
                                  std::string& method, 
                                  std::string& path);
    int connectToBackend(const BackendServer& backend);
    bool forwardRequest(int backend_socket, const std::string& request);
    std::string receiveResponse(int backend_socket);
    
    // Utility
    void logMessage(const std::string& prefix, const std::string& message);
};

#endif // LOAD_BALANCER_H
