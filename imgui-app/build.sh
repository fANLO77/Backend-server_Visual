#!/bin/bash
cd "$(dirname "$0")"
cmake --build build --config Release 2>&1
echo "Build complete. Run: ./build/tracker_app"
