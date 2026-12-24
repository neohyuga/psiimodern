#!/usr/bin/env bash
# Runs inside the image of the Containerfile. /src is the checkout.
set -euo pipefail
python3 -B /src/tools/components.py /work/components --only Nuked-OPN2 --download
cmake -S /src -B /work/build -G Ninja -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DPSII_INPUTS=/work/components -DCMAKE_PREFIX_PATH=/opt/sdl \
    "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O2 -g0" "-DCMAKE_C_FLAGS_RELWITHDEBINFO=-O2 -g0" \
    "-DCMAKE_EXE_LINKER_FLAGS=-static-libstdc++ -static-libgcc" \
    -DCMAKE_BUILD_RPATH_USE_ORIGIN=ON -DCMAKE_SKIP_BUILD_RPATH=ON '-DCMAKE_INSTALL_RPATH=$ORIGIN/../lib'
cmake --build /work/build --target psiimodern
app=/work/AppDir
rm -rf "$app"
cmake --install /work/build --prefix "$app/usr" --strip
mkdir -p "$app/usr/lib" "$app/usr/share/licenses/psiimodern"
cp -L /opt/sdl/lib/libSDL2-2.0.so.0 "$app/usr/lib/"
cp /src/LICENSE "$app/usr/share/licenses/psiimodern/LICENSE"
cp /opt/sdl/share/licenses/SDL2/LICENSE.txt "$app/usr/share/licenses/psiimodern/SDL2-LICENSE"
cp /work/components/Nuked-OPN2/LICENSE "$app/usr/share/licenses/psiimodern/Nuked-OPN2-LICENSE"
install -m644 /src/packaging/linux/psiimodern.desktop /src/packaging/linux/psiimodern.png "$app/"
ln -s usr/bin/psiimodern "$app/AppRun"
mkdir -p /work/out
ARCH=x86_64 /opt/appimage/AppRun --no-appstream --runtime-file /opt/runtime "$app" /work/out/PSIIModern-x86_64.AppImage
