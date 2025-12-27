# Sentinel - HTTP Load Balancer

A multi-threaded Layer 7 HTTP load balancer written in pure C++ with zero external dependencies. Built to demonstrate systems programming, network I/O, and concurrent programming skills.

## Overview

Sentinel is a custom-built load balancer that distributes incoming HTTP traffic across multiple backend servers. It operates at Layer 7 (Application Layer) by parsing HTTP request lines and making routing decisions based on application-level data.

### Layer 7 vs Layer 4

**Layer 4 (Transport Layer)**
- Operates on TCP/UDP packets
- Makes routing decisions based on IP addresses and port numbers
- Cannot inspect application data
- Faster but less intelligent

**Layer 7 (Application Layer)**
- Parses application protocols (HTTP in our case)
- Inspects HTTP methods, URLs, headers
- Enables content-based routing
- More flexible and powerful

Sentinel parses the HTTP request line (`GET /api/users HTTP/1.1`) to extract the method and path, classifying it as a Layer 7 load balancer.

## Architecture

```
                                    ┌──────────────────┐
                                    │   Backend Pool   │
                                    │   (Protected by  │
                                    │     Mutex)       │
                                    └────────┬─────────┘
                                             │
                                             │
    ┌─────────────┐          ┌──────────────▼──────────────┐
    │   Client 1  │─────────▶│                             │
    └─────────────┘          │    Sentinel Load Balancer   │
                             │      (Port 8080)            │
    ┌─────────────┐          │                             │
    │   Client 2  │─────────▶│   - Round Robin Selection   │
    └─────────────┘          │   - HTTP Parsing            │
                             │   - Health Checking         │
    ┌─────────────┐          │   - Thread Pool             │
    │   Client N  │─────────▶│                             │
    └─────────────┘          └──────────────┬──────────────┘
                                            │
                             ┌──────────────┼──────────────┐
                             │              │              │
                     ┌───────▼──────┐  ┌────▼─────┐  ┌────▼─────┐
                     │  Backend 1   │  │Backend 2 │  │Backend 3 │
                     │ 127.0.0.1    │  │127.0.0.1 │  │127.0.0.1 │
                     │   :8081      │  │  :8082   │  │  :8083   │
                     └──────────────┘  └──────────┘  └──────────┘
```

## Load Balancing Algorithm: Round Robin

Round Robin distributes requests sequentially across all healthy backend servers:

1. Request 1 → Backend A
2. Request 2 → Backend B
3. Request 3 → Backend C
4. Request 4 → Backend A (cycle repeats)

**Advantages:**
- Simple and fair distribution
- No complex calculations needed
- Works well when backends have similar capacity

**Implementation:**
We maintain an index that increments after each request, wrapping around using modulo arithmetic.

## Fault Tolerance

Sentinel implements active health monitoring:

### Health Check Thread
- Runs every 5 seconds in a background thread
- Attempts TCP connection to each backend
- Marks servers as healthy/unhealthy based on connectivity

### Automatic Recovery
- Unhealthy backends are removed from the active pool
- Failed backends are continuously monitored
- Automatically re-added when they recover
- No manual intervention required

### Graceful Degradation
- System continues operating with remaining healthy backends
- Clients experience no downtime during backend failures

## Thread Safety

Sentinel uses multiple threads concurrently:

### Thread Architecture
1. **Main Thread**: Accepts incoming connections
2. **Worker Threads**: One per client connection (detached)
3. **Health Check Thread**: Background monitoring

### Synchronization Strategy
- Backend server list is shared state
- Protected by `std::mutex`
- `std::lock_guard` ensures automatic lock release
- Prevents race conditions between workers and health checker

### Critical Sections
```cpp
{
    std::lock_guard<std::mutex> lock(mutex_);
    // Access shared backend list safely
}  // Lock automatically released
```

## Building the Project

### Prerequisites
- Linux, macOS, or WSL2
- g++ with C++17 support
- make

### Compilation
```bash
make
```

This produces the `sentinel` executable.

### Clean Build
```bash
make clean
make
```

## Testing the Load Balancer

### Step 1: Start Backend Servers

Open three separate terminals and start Python HTTP servers:

```bash
# Terminal 1
python3 -m http.server 8081

# Terminal 2
python3 -m http.server 8082

# Terminal 3
python3 -m http.server 8083
```

### Step 2: Start Sentinel

```bash
./sentinel
```

Expected output:
```
[Sentinel] Starting load balancer on port 8080...
[Sentinel] Managing 3 backend servers
[Health Check] Starting health check thread...
[Sentinel] Load balancer ready. Press Ctrl+C to stop.
```

### Step 3: Send Requests

```bash
# Terminal 4
curl http://localhost:8080/

# Send multiple requests to see round-robin distribution
for i in {1..6}; do curl http://localhost:8080/test.html; done
```

### Step 4: Test Fault Tolerance

1. Stop one backend server (Ctrl+C in one of the Python terminals)
2. Wait 5-10 seconds for health check to detect failure
3. Continue sending requests - they'll be distributed among healthy backends
4. Restart the stopped server
5. Watch it automatically rejoin the pool

### Expected Behavior

```
[Worker] Client connected from 127.0.0.1:xxxxx
[Worker] Parsed HTTP: GET /index.html
[Worker] Forwarding to backend 127.0.0.1:8081
[Worker] Received 512 bytes from backend
[Worker] Sent 512 bytes to client

[Health Check] Backend 127.0.0.1:8082 is DOWN
[Health Check] 2/3 backends healthy

[Health Check] Backend 127.0.0.1:8082 is UP (recovered)
[Health Check] 3/3 backends healthy
```

## Technical Implementation Details

### Socket Programming
- Uses POSIX socket API (`socket`, `bind`, `listen`, `accept`)
- Blocking I/O for simplicity
- Proper error handling and resource cleanup
- `SO_REUSEADDR` to avoid "Address already in use" errors

### HTTP Parsing
Minimal but correct HTTP/1.1 parsing:
```
GET /path/to/resource HTTP/1.1
│   │                 │
│   │                 └── Version
│   └── Path
└── Method
```

We extract method and path using simple string parsing, sufficient for Layer 7 classification.

### Memory Management
- RAII principles throughout
- Socket descriptors closed in destructors
- No manual memory management
- Automatic resource cleanup via C++ idioms

### Concurrency Model
- One thread per connection (thread-per-request)
- Detached threads for fire-and-forget workers
- Suitable for moderate traffic loads
- Could be extended to thread pool for high throughput

## Limitations and Future Improvements

### Current Limitations
1. **No HTTPS support** - Only handles plain HTTP
2. **Basic HTTP parsing** - Doesn't validate full RFC compliance
3. **No request buffering** - Large requests may fail
4. **Thread-per-request** - Not optimal for thousands of connections
5. **No sticky sessions** - Each request is independent
6. **No weighted balancing** - All backends treated equally

### Potential Enhancements
- **Thread Pool**: Pre-allocated worker threads for better scalability
- **Least Connections**: More sophisticated load balancing algorithm
- **Content-Based Routing**: Route based on URL patterns or headers
- **SSL/TLS**: Add HTTPS support using OpenSSL
- **Configuration File**: YAML/JSON config instead of hardcoded backends
- **Metrics**: Request counts, latency tracking, throughput monitoring
- **Access Logs**: Structured logging for analytics
- **Connection Pooling**: Reuse backend connections

## Project Structure

```
Sentinel/
├── main.cpp              # Entry point and initialization
├── LoadBalancer.h        # Class declaration
├── LoadBalancer.cpp      # Core load balancing logic
├── Makefile              # Build configuration
└── README.md             # This file
```

## Learning Outcomes

This project demonstrates:
- ✅ Systems programming in C++
- ✅ POSIX socket API usage
- ✅ Multi-threaded application design
- ✅ Mutex-based synchronization
- ✅ Network protocol implementation (HTTP)
- ✅ Fault-tolerant system design
- ✅ Clean code organization and documentation

## Contributing

This is a portfolio/educational project. Feel free to fork and extend it!

## License

MIT License - Free to use for learning and portfolio purposes.

---

**Built with:** Pure C++17, POSIX sockets, Standard Library threading

**Target Use Case:** Systems engineering interviews, embedded systems roles, platform engineering positions
