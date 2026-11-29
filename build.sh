#!/usr/bin/env bash
# Noodle build. Deps (Fedora): gtkmm4.0-devel spdlog-devel libepoxy-devel glm-devel cmake gcc-c++
#                    (Ubuntu): libgtkmm-4.0-dev libspdlog-dev libepoxy-dev libglm-dev cmake g++
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"
if [ ! -f build/CMakeCache.txt ] && command -v ninja >/dev/null; then
    cmake -B build -G Ninja
else
    cmake -B build
fi
cmake --build build -j"$(nproc)"
echo ""
echo "Built: ./build/noodle  and  ./build/noodle_selftest"
