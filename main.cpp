#include "LoadBalancer.h"
#include <iostream>
#include <vector>
#include <csignal>
#include <memory>

// Global pointer for signal handling
std::unique_ptr<LoadBalancer> g_balancer = nullptr;

// Signal handler for graceful shutdown
void signalHandler(int signal) {
    std::cout << "\n[Main] Received shutdown signal (" << signal << ")" << std::endl;
    if (g_balancer) {
        g_balancer->stop();
    }
    std::cout << "[Main] Sentinel stopped." << std::endl;
    exit(0);
}

int main() {
    // Setup signal handlers for graceful shutdown
    signal(SIGINT, signalHandler);   // Ctrl+C
    signal(SIGTERM, signalHandler);  // kill command
    
    // Define backend servers
    // In production, these would come from a config file
    std::vector<BackendServer> backends = {
        BackendServer("127.0.0.1", 8081),
        BackendServer("127.0.0.1", 8082),
        BackendServer("127.0.0.1", 8083)
    };
    
    // Port for load balancer to listen on
    const int LISTEN_PORT = 8080;
    
    try {
        // Create and start load balancer
        g_balancer = std::make_unique<LoadBalancer>(LISTEN_PORT, backends);
        g_balancer->start();
    } catch (const std::exception& e) {
        std::cerr << "[Main] Fatal error: " << e.what() << std::endl;
        return 1;
    }
    
    return 0;
}
