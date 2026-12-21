# Проверка сборки Sunshine на macOS

21 декабря 2026 на macOS 27.2.1 arm64 с SDK 27.3, Apple Clang 21 и
CMake 4.3 собраны штатная цель `sunshine` в Release и её Web UI.
В сборке отключены трей, документация и тесты upstream.
Основой служит [Sunshine 2ad5224a](https://github.com/LizardByte/Sunshine/commit/2ad5224a79f5c89a9ca064d0c4a75efe81474338).
В локальном форке на момент проверки добавлен только `src/dock/pairing/server.cpp`.
Штатная цель его не компилирует, что проверено по `link.txt`.
При повторной конфигурации из каталога `sunshine` в метаданные попал локальный
коммит `4d771c0d`. При вызове из родительского каталога CMake берёт номер
коммита родительского репозитория.

Результат проверки лежит в `build/orig-sun/Sunshine.app`. Для этого
тестового пакета сохранены штатные идентификатор и пути поиска настроек
Sunshine. Для проверки командной строки использовался изолированный `HOME`.
Приложение не устанавливалось, сервер, проверка захвата и игровая сессия
не запускались. Не использовать этот пакет как Wireless Dock.

## Как повторить

Команды выполняются из корня `wireless-dock` после получения подмодулей Sunshine.
Использованы Homebrew OpenSSL 3.6.4, системный libcurl 8.7.1, Node.js 22.19.0
и npm 10.9.3. Файлы сборки, включая зависимости, создаются внутри `build`.

```sh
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

## Наблюдения

- Первая конфигурация прервалась на отсутствующем pkg-config. Для повторной
  попытки локально собраны pkgconf 2.4.3 и miniupnpc 2.3.3, а данные для
  `libcurl.pc` получены из `/usr/bin/curl-config`. В `otool -L` видна системная
  `/usr/lib/libcurl.4.dylib`. CMake загрузил Boost 1.93.0, TPCircularBuffer,
  libvirtualhid и пакет FFmpeg `LizardByte/build-deps v2026.1207.15500`.
- Штатная цель `web-ui` запускает npm в дереве исходников. Здесь потребовалась
  изолированная копия ресурсов с исходным lock-файлом и конфигурацией Vite.
  npm выдал предупреждения об ограничениях Node у части зависимостей.
  Vite 8.4.2 собрал 2676 модулей, в приложении проверено наличие `assets/web/index.html`.
- Для .app файл `apps.json` штатно попадает в ресурсы на этапе install.
  Без его копирования в build первая команда `--version` вернула 0, но вывела
  ошибку создания конфигурации. После добавления штатного ресурса и пересборки
  проверены вывод версии и создание профиля в изолированном каталоге.
- Линкер предупредил о повторных ссылках на Boost.Filesystem, libswscale
  и libavutil. Проверка не охватывает подписание, перенос приложения на
  другой Mac, доступ к системным разрешениям и совместимость с клиентами.
