# Building upstream Sunshine on macOS

This is a historical experiment with a separate full upstream checkout.
For Wireless Dock itself, follow the [Mac build guide](../BUILD_MACOS.md).
The source subset under `third_party/` intentionally omits the upstream web application.

On December 21, 2026, the upstream `sunshine` Release target and web UI
built successfully on arm64 macOS 27.2.1 using SDK 27.3, Apple Clang 21 and
CMake 4.3. The build disabled the tray, upstream documentation and tests.

The baseline was [Sunshine 2ad5224a](https://github.com/LizardByte/Sunshine/commit/2ad5224a79f5c89a9ca064d0c4a75efe81474338).
At the time of the check, the local fork added only
`src/dock/pairing/server.cpp`. The upstream target excluded that file, as
confirmed by `build/orig-sun/CMakeFiles/sunshine.dir/link.txt`. Reconfiguring
from inside `sunshine` embedded local commit `4d771c0d` in the build metadata.
When invoked from the parent directory, CMake picked up the parent repository's
commit instead. Later revisions of the Dock fork contain additional changes.

**This is an upstream build check.** The resulting
`build/orig-sun/Sunshine.app` keeps Sunshine's original bundle identifier
and configuration search paths. The command-line checks used an isolated
`HOME`. The app was never installed. The server, screen capture and a game
streaming session were outside the scope of this check. Use the
[Wireless Dock build instructions](../BUILD_MACOS.md) for the actual host.

## Reproduce the build

Start in the `wireless-dock` root with the Sunshine submodules initialized.
The recorded run used Homebrew OpenSSL 3.6.4, system libcurl 8.7.1,
Node.js 22.19.0 and npm 10.9.3. The commands use Bash brace expansion and
place the build tree, local dependencies and a copy of the web assets under
`build/`.

```bash
d="$PWD/build/sun-local"
mkdir -p "$d/pc" "$d/ui" "$d/home"
(
  cd "$d" || exit 1
  curl -fL -o pkgconf.tar.xz https://distfiles.ariadne.space/pkgconf/pkgconf-2.4.3.tar.xz
  curl -fL -o miniupnpc.tar.gz https://codeload.github.com/miniupnp/miniupnp/tar.gz/refs/tags/miniupnpc_2_3_3
  tar -xf pkgconf.tar.xz
  tar -xf miniupnpc.tar.gz
  (cd pkgconf-2.4.3 && ./configure --disable-shared --enable-static && make -j6)
  cmake -S miniupnp-miniupnpc_2_3_3/miniupnpc -B mini-build \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$d/prefix" \
    -DUPNPC_BUILD_SHARED=OFF -DUPNPC_BUILD_TESTS=OFF -DUPNPC_BUILD_SAMPLE=OFF
  cmake --build mini-build --parallel 6 --target install
)
printf 'Name: libcurl\nDescription: Apple SDK libcurl\nVersion: %s\nLibs: %s\nCflags: %s\n' \
  "$(/usr/bin/curl-config --version | cut -d' ' -f2)" "$(/usr/bin/curl-config --libs)" \
  "$(/usr/bin/curl-config --cflags)" > "$d/pc/libcurl.pc"

(
  cd sunshine || exit 1
  PKG_CONFIG_PATH="$d/pc:$d/prefix/lib/pkgconfig:/opt/homebrew/lib/pkgconfig" \
  cmake -S . -B ../build/orig-sun -DCMAKE_BUILD_TYPE=Release \
    -DOPENSSL_ROOT_DIR=/opt/homebrew/opt/openssl@3 -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DBUILD_TESTS=OFF -DBUILD_DOCS=OFF -DSUNSHINE_ENABLE_TRAY=OFF \
    -DPKG_CONFIG_EXECUTABLE="$d/pkgconf-2.4.3/pkgconf" \
    -DCMAKE_EXE_LINKER_FLAGS="-L\"$d/prefix/lib\""
)
cp -R sunshine/{package.json,package-lock.json,sunshine.svg,vite.config.js,src_assets} "$d/ui/"
(
  cd "$d/ui" || exit 1
  npm ci --no-fund --no-audit --ignore-scripts --cache "$d/npm-cache"
  env -u CODECOV_TOKEN -u GITHUB_REPOSITORY \
    SUNSHINE_ASSETS_DIR="$PWD/../../orig-sun" SUNSHINE_SOURCE_ASSETS_DIR="$PWD/src_assets" \
    SUNSHINE_LIBVIRTUALHID_ICON="$PWD/../../orig-sun/_deps/libvirtualhid-src/libvirtualhid.svg" \
    node node_modules/vite/bin/vite.js build
)
cp -R sunshine/src_assets/macos/assets/. build/orig-sun/assets/
cmake --build build/orig-sun --target sunshine --parallel 6

bin=build/orig-sun/Sunshine.app/Contents/MacOS/Sunshine
file "$bin"
HOME="$d/home" "$bin" --help
HOME="$d/home" "$bin" --version
```

## Build notes

- **Dependency discovery.** The first configuration stopped because
  `pkg-config` was missing. The retry built pkgconf 2.4.3 and miniupnpc 2.3.3
  locally and generated `libcurl.pc` from `/usr/bin/curl-config`. The output
  of `otool -L` showed the system library `/usr/lib/libcurl.4.dylib`. CMake
  fetched Boost 1.93.0, TPCircularBuffer, libvirtualhid and the FFmpeg
  package from `LizardByte/build-deps v2026.1207.15500`.
- **Web assets.** The upstream `web-ui` target runs npm in the source tree.
  This check ran Vite in an isolated copy with the original lockfile and
  configuration. npm warned that some dependencies expected other Node.js
  versions. Vite 8.4.2 processed 2,676 modules. The bundle contained
  `Contents/Resources/assets/web/index.html`.
- **Application configuration.** The normal install step copies `apps.json`
  into the bundle. Without it, the first `--version` call returned exit
  status 0 but reported a configuration error. Copying the upstream macOS
  assets before rebuilding supplied `Contents/Resources/assets/apps.json`.
  The follow-up check verified the version output and creation of a profile
  under the isolated home directory.
- **Remaining checks.** The linker warned about duplicate references to
  Boost.Filesystem, libswscale and libavutil. This check did not cover
  signing, moving the bundle to a different Mac, system permissions or
  client compatibility.
