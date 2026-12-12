#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
emcmake cmake -B build-web -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-web --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
cp web/{index.html,style.css,app.js,diagnostics.js,worker.js} LICENSE THIRD_PARTY_NOTICES.md build-web/site/
python3 web/examples.py > build-web/site/examples.json
node web/test.cjs
