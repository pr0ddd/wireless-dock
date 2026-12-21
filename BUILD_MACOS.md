# Сборка Wireless Dock Host на macOS

Проверенная среда — Apple M4 Pro arm64, macOS 27.2.1, SDK macOS 27.3,
Apple Clang 21, Homebrew Qt 6.11.1, OpenSSL 3, FFmpeg 8 и CMake.
Нужны Qt Widgets, Network, Multimedia, Quick Controls, QML, Expat,
libavcodec, libavutil, libswscale, Python 3.9+ и Apple frameworks. Homebrew
OpenSSL 3 выбирается явно для совместимости с Qt TLS.

Работайте из каталога wireless-dock. После нового Git checkout верхнего проекта
сначала восстановите три вложенных репозитория. Архив исходников из dist уже
содержит нужный код и git-подмодули, шаг восстановления ему не нужен.

```sh
python3 scripts/forks.py restore
python3 scripts/forks.py verify
```

Сборка из архива или подготовленного дерева

```sh
cmake -S . -B build/dock -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)" \
  -DCMAKE_PREFIX_PATH="$(brew --prefix)" -DCMAKE_BUILD_TYPE=Release -DWD_RENDER_TESTS=ON
cmake --build build/dock --parallel 6
ctest --test-dir build/dock --output-on-failure
scripts/build-macos.sh
```

Последний шаг запускает проверки, собирает переносимое приложение с нужными
плагинами Cocoa и OpenSSL, проверяет пути библиотек, локальную подпись и DMG.
Опция `--host-only` пропускает клиентские цели. Существующее рабочее приложение
в dist не заменяется автоматически. Образ создаётся в dist/WirelessDock-Host-arm64.dmg.
Для локальной разработки используется подпись ad hoc. Для постоянной подписи
Developer ID и нотарификации см. [сборку релиза](docs/mac-releases.md). Архив клиента Windows
собирается на самом ПК. Сведения о независимой сборке обычного Sunshine находятся
в [отчёте](docs/upstream-sunshine.md).

## Редактор профиля Windows в пакете Mac

Упаковка требует `qmlimportscanner` и `macdeployqt` из того же комплекта Qt,
что и `qmake`. В приложение встраиваются `Main.qml` и `ScreenMap.qml` через QRC.
Скрипт находит зависимости по исходникам в `windows-client/ui`, переносит
используемые модули Qt Quick, Controls Basic, Layouts и Window в
`Contents/Resources/qml`, а их нативные плагины — в `Contents/PlugIns/quick`.
Включены Qt Network, TLS с OpenSSL и плагин Darwin для Qt Multimedia.

Перед созданием DMG скрипт проверяет ссылки на библиотеки и локальную
подпись, затем запускает редактор из собранного пакета в режиме
`--check-panel` без запуска сервера. Используются offscreen и программная
отрисовка тестового окна. Видеокодирование при этом не включается.
В журнале `build/deploy.*.panel.log` можно проверить, откуда загрузились
QML и библиотеки. Если приложение загрузило зависимости из Homebrew,
сборка образа прерывается. Такой тест не заменяет запуск из Finder на
другом Mac и проверку сохранения профиля при активном подключении к ПК.

## Разрешения

Приложение из dist имеет идентификатор local.wirelessdock.Host. Внутренний
тестовый bundle получает суффикс .Development. Не запускайте несколько копий
хоста одновременно. Запуск из терминала может использовать разрешения запускающей
программы. Проверяйте отдельно запуск через Finder и меню хоста.

При изменении ad hoc подписи система может сохранить переключатель для старой
версии. Если журнал сообщает `screen=0`, а переключатель включён, удалите
устаревшую запись приложения из верхнего списка записи экрана. Добавьте
актуальное приложение через «+», согласитесь на перезапуск. Для ввода отдельно
добавьте его в «Универсальный доступ». Удалять все разрешения macOS не нужно.
Документация Apple описывает [точечный сброс по службе и bundle ID](https://developer.apple.com/documentation/xcode/resetting-access-to-protected-resources-in-macos).
После сброса подтвердите новый запрос сами. При запросе Связки ключей
проверьте имя Wireless Dock Host и назначение собственной локальной идентичности.
Ключи и PIN не следует копировать в логи.

Файл состояния находится в `~/Library/Application Support/WirelessDock/WirelessDockHost/host.log`.
В нём есть времена UTC, разрешения, адрес подключённого ПК и причины остановки.
Настройки QSettings и ключи Keychain хранятся отдельно. Переустановка поверх
другой локальной подписи иногда требует повторного подтверждения в Keychain.
Дальнейшие выпуски следует подписывать постоянной доверенной идентичностью.
Не меняйте подпись используемого bundle во время сеанса.

## Контрольные запуски

```sh
build/dock/mac-host/displays/wd-display-probe
build/dock/mac-host/capture/wd-capture-probe
python3 scripts/trial.py --help
```

Стандартные пробы не создают экранов. Полные испытания выполняйте только
после завершения обычного сеанса. Примеры и условия — в benchmarks/README.md.
