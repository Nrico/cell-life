#!/bin/sh
# Builds the same program for a computer, to make pictures without a board. Run "pio run" once first.
cd "$(dirname "$0")/.."
GFX=".pio/libdeps/d1_mini_lite/Adafruit GFX Library/src"
${CXX:-c++} -O2 -std=c++17 -w -DARDUINO=100 -Ihost/shim "-I$GFX" -o host/host host/host_main.cpp "$GFX/Adafruit_GFX.cpp" && echo "built host/host"
