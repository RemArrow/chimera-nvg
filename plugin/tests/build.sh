#!/bin/sh
cd "$(dirname "$0")/.." && $HOME/.cache/patches-job/zigenv/bin/python -m ziglang c++ -target x86_64-windows-gnu -std=c++20 -O2 -shared -s -DUNICODE -D_UNICODE -I $HOME/geronimo-revolver/ref/geronimo-mod-loader/include tests/ChimeraDev.cpp -o build/ChimeraDev.dll && rm -f build/ChimeraDev.lib
