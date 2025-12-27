#!/bin/bash

# Sentinel Load Balancer Testing Script
# This script automates the testing process

echo "=========================================="
echo "  Sentinel Load Balancer - Test Suite"
echo "=========================================="
echo ""

# Check if sentinel is built
if [ ! -f "./sentinel" ]; then
    echo "[ERROR] sentinel executable not found!"
    echo "Please run 'make' first to build the project."
    exit 1
fi

# Check if curl is installed
if ! command -v curl &> /dev/null; then
    echo "[ERROR] curl is not installed!"
    echo "Please install curl: sudo apt-get install curl"
    exit 1
fi

echo "[INFO] Starting 3 backend HTTP servers..."
echo ""

# Start backend servers in background
python3 -m http.server 8081 &> /dev/null &
PID1=$!
echo "[Backend 1] Started on port 8081 (PID: $PID1)"

python3 -m http.server 8082 &> /dev/null &
PID2=$!
echo "[Backend 2] Started on port 8082 (PID: $PID2)"

python3 -m http.server 8083 &> /dev/null &
PID3=$!
echo "[Backend 3] Started on port 8083 (PID: $PID3)"

# Give servers time to start
sleep 2

echo ""
echo "[INFO] Starting Sentinel load balancer..."
./sentinel &> sentinel.log &
SENTINEL_PID=$!
echo "[Sentinel] Started (PID: $SENTINEL_PID)"

# Give load balancer time to start
sleep 2

echo ""
echo "=========================================="
echo "  Running Tests"
echo "=========================================="
echo ""

# Test 1: Basic connectivity
echo "[Test 1] Testing basic connectivity..."
RESPONSE=$(curl -s -o /dev/null -w "%{http_code}" http://localhost:8080/)
if [ "$RESPONSE" == "200" ]; then
    echo "✓ PASSED: Load balancer responding"
else
    echo "✗ FAILED: Load balancer not responding (HTTP $RESPONSE)"
fi
echo ""

# Test 2: Round-robin distribution
echo "[Test 2] Testing round-robin distribution (6 requests)..."
for i in {1..6}; do
    curl -s http://localhost:8080/ > /dev/null
    echo "  Request $i sent"
done
echo "✓ Check sentinel.log to verify round-robin distribution"
echo ""

# Test 3: Fault tolerance
echo "[Test 3] Testing fault tolerance..."
echo "  Stopping backend 2 (port 8082)..."
kill $PID2
sleep 6  # Wait for health check

echo "  Sending requests (should route to backends 1 and 3)..."
for i in {1..4}; do
    curl -s http://localhost:8080/ > /dev/null
done
echo "✓ Check sentinel.log to verify no routing to backend 2"
echo ""

# Test 4: Backend recovery
echo "[Test 4] Testing backend recovery..."
echo "  Restarting backend 2..."
python3 -m http.server 8082 &> /dev/null &
PID2=$!
sleep 6  # Wait for health check to detect recovery

echo "  Sending requests (should route to all 3 backends again)..."
for i in {1..6}; do
    curl -s http://localhost:8080/ > /dev/null
done
echo "✓ Check sentinel.log to verify backend 2 is back in rotation"
echo ""

echo "=========================================="
echo "  Test Summary"
echo "=========================================="
echo ""
echo "All tests completed!"
echo "Review sentinel.log for detailed output:"
echo "  tail -f sentinel.log"
echo ""
echo "To stop all services:"
echo "  kill $SENTINEL_PID $PID1 $PID2 $PID3"
echo ""
echo "Press Ctrl+C to cleanup and exit..."

# Wait for user interrupt
trap "echo ''; echo 'Cleaning up...'; kill $SENTINEL_PID $PID1 $PID2 $PID3 2>/dev/null; echo 'Done.'; exit 0" INT
wait
