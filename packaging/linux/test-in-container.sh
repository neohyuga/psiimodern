#!/usr/bin/env bash
# The checks that need no cartridge. Runs inside the image of the Containerfile.
set -euo pipefail
python3 -B /src/tools/components.py /work/inputs --download
cmake -S /src -B /work/test -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DPSII_INPUTS=/work/inputs \
    -DCMAKE_PREFIX_PATH=/opt/sdl -DPython3_EXECUTABLE=/usr/bin/python3.11 \
    "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O2" "-DCMAKE_C_FLAGS_RELWITHDEBINFO=-O2"
cmake --build /work/test
ctest --test-dir /work/test --output-on-failure --timeout 600 -j "$(nproc)"
