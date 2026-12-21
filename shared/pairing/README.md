# Сопряжение Wireless Dock

Клиент использует Gen 7 API `LiAllocatePairingContext` и `LiNextPairingStep` из
[moonlight-common-c](../../moonlight-common-c/src/Pairing.c). Сервер
[адаптирован в форке Sunshine](../../sunshine/src/dock/pairing/server.cpp)
из [nvhttp.cpp](../../sunshine/src/nvhttp.cpp) и напрямую компилирует
[crypto.cpp](../../sunshine/src/crypto.cpp). У всех трёх исходных проектов
в репозиториях опубликован текст GPLv3. Файлы адаптации распространяются под GPLv3.

## Контракт

Обе стороны используют [QSslSocket](https://doc.qt.io/qt-6/qsslsocket.html)
с OpenSSL. Выбирать плагин `openssl` нужно до создания любых объектов TLS. Сначала
установить TLS с предъявлением сертификатов с обеих сторон. Новый сертификат
принимается только для явно запрошенной процедуры сопряжения. До её успешного
завершения удалённая сторона не имеет доступа к экрану, вводу и другим данным.

В один двусторонний канал передаются параметры пяти запросов `/pair` и
ответы XML. Протокол сообщений Dock требует собственный клиент и сервер.
Версия Gen 7 фиксирована на уровне протокола, поэтому запрос `/serverinfo`
пропущен. В обмене используются производная ключа от PIN и соли, два
независимых challenge, подписи секретов, сверка сертификатов с TLS и
подтверждение `pairchallenge`. Сервер хранит состояние на время одного
соединения. Клиент проверяет сертификат до отправки своего challenge и при
получении от Moonlight финального запроса с обязательной проверкой TLS.

- `loadIdentity("host")` и `loadIdentity("client")` возвращают отдельные пары
  `cert` и `key`. Сертификаты RSA-3072 создаёт Sunshine. В macOS используется
  [Keychain](https://developer.apple.com/documentation/security/adding-a-password-to-the-keychain),
  service `org.wirelessdock.identity.v1`, account из вызова. В Windows ключи защищены
  [DPAPI](https://learn.microsoft.com/en-us/windows/win32/api/dpapi/nf-dpapi-cryptprotectdata)
  текущего пользователя, файлы лежат в `AppLocalDataLocation/identities`.
  Сбой хранилища прерывает запуск, автоматической замены идентичности нет.
- `generatePin()` выдаёт четыре цифры. Сохранять ведущие нули.
  Владелец соединения отвечает за одноразовость PIN, ограничение времени,
  число одновременных запросов и защиту от частых попыток.
- Создать `Client` и `Server` с локальной идентичностью, `peerCertificate()`
  текущего TLS-соединения и PIN. Первый запрос выдаёт `Client::next()`.
  Далее передавать `Step::message` одной стороны в `next` другой стороны.
- Вносить удалённый сертификат в список доверенных только при
  `Step::paired == true`. Сервер при этом отправляет последний ответ.
  Клиент завершает протокол с пустым `message`. При исключении закрыть
  соединение, уничтожить обе стороны и запросить новый PIN. Обработка
  повторного подключения, удаление доверия и проверка разрешений относятся
  к владельцу соединения. Никогда не записывать PIN и содержимое обмена в лог.

## Проверка на macOS

Из корня `wireless-dock`, с полученными подмодулями moonlight-common-c,
установленными Qt 6.4+, OpenSSL 3, Expat и компилятором C++20:

```sh
cmake -S shared/pairing -B build/pairing -DCMAKE_BUILD_TYPE=Release \
  -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)" -DBUILD_TESTING=ON
cmake --build build/pairing --parallel 4
ctest --test-dir build/pairing --output-on-failure
```

Локальные тесты на arm64 с Qt 6.11.1 и OpenSSL 3.6.4 прошли в Release и в
Debug с AddressSanitizer и UndefinedBehaviorSanitizer. Выполнены полные
обмены с одноразовыми сертификатами, включая PIN с ведущими нулями.
Проверены отказ при ошибочном PIN, некорректных полях, нарушении порядка,
повторе сообщения, повреждении подписи и несовпадении сертификатов.
Тест библиотеки передаёт сообщения в памяти, не открывает сетевых сокетов и
не обращается к системному хранилищу. Keychain и Windows DPAPI требуют
отдельного теста установленного приложения с постоянной идентичностью.
