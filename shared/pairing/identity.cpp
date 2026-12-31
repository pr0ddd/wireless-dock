// SPDX-License-Identifier: GPL-3.0-only
#include "../../third_party/sunshine/src/crypto.h"
#include <wd/pairing.hpp>
#include <QCryptographicHash>
#include <QScopeGuard>
#include <stdexcept>

#if defined(Q_OS_MACOS)
#include <Security/Security.h>
#elif defined(Q_OS_WIN)
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <qt_windows.h>
#include <dpapi.h>
#endif

namespace wd::pairing {
namespace {

QByteArray generate() {
    // Both endpoints present a certificate. Moonlight's LiGenerateClientKeyPair
    // produces a clientAuth-only identity, so use Sunshine's generator for both.
    auto creds = crypto::gen_creds("Wireless Dock", 3072);
    const auto wipe = qScopeGuard([&] { OPENSSL_cleanse(creds.pkey.data(), creds.pkey.size()); });
    QByteArray data = QByteArray::fromStdString(creds.x509);
    data.reserve(data.size() + 1 + creds.pkey.size());
    data += '\0';
    data.append(creds.pkey.data(), creds.pkey.size());
    return data;
}

Identity decode(const QByteArray& data) {
    const auto split = data.indexOf('\0');
    if (split <= 0 || data.size() <= split + 1 || data.size() > 32768)
        throw std::runtime_error("Invalid Wireless Dock identity");
    auto pem = data.mid(split + 1);
    const auto wipe = qScopeGuard([&] { OPENSSL_cleanse(pem.data(), pem.size()); });
    Identity id{QSslCertificate(data.left(split)), QSslKey(pem, QSsl::Rsa)};
    if (id.cert.isNull() || id.key.isNull())
        throw std::runtime_error("Cannot open Wireless Dock identity using the Qt TLS backend");
    auto cert = crypto::x509({data.constData(), static_cast<size_t>(split)});
    auto key = crypto::pkey({pem.constData(), static_cast<size_t>(pem.size())});
    if (!cert || !key || X509_check_private_key(cert.get(), key.get()) != 1)
        throw std::runtime_error("Wireless Dock key and certificate do not match");
    return id;
}

#if defined(Q_OS_MACOS)
QByteArray persistent(const QString& account) {
    const auto name = account.toCFString();
    const auto query = CFDictionaryCreateMutable(nullptr, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const auto release = qScopeGuard([&] { CFRelease(query); CFRelease(name); });
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, CFSTR("org.wirelessdock.identity.v1"));
    CFDictionarySetValue(query, kSecAttrAccount, name);
    CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);

    CFTypeRef found = nullptr;
    const auto status = SecItemCopyMatching(query, &found);
    if (status == errSecSuccess) {
        const auto freeItem = qScopeGuard([&] { CFRelease(found); });
        if (CFGetTypeID(found) != CFDataGetTypeID())
            throw std::runtime_error("Unexpected Wireless Dock Keychain item type");
        return QByteArray::fromCFData(static_cast<CFDataRef>(found));
    }
    if (status != errSecItemNotFound)
        throw std::runtime_error("Could not read the Wireless Dock identity from Keychain");

    auto data = generate();
    const auto bytes = data.toCFData();
    const auto freeBytes = qScopeGuard([&] { CFRelease(bytes); });
    CFDictionaryRemoveValue(query, kSecReturnData);
    CFDictionarySetValue(query, kSecValueData, bytes);
    if (SecItemAdd(query, nullptr) != errSecSuccess) {
        OPENSSL_cleanse(data.data(), data.size());
        throw std::runtime_error("Could not add the Wireless Dock identity to Keychain");
    }
    return data;
}
#elif defined(Q_OS_WIN)
QByteArray dpapi(QByteArray& data, bool protect) {
    DATA_BLOB input{static_cast<DWORD>(data.size()), reinterpret_cast<BYTE*>(data.data())};
    DATA_BLOB output{};
    const auto ok = protect
        ? CryptProtectData(&input, L"Wireless Dock identity", nullptr, nullptr, nullptr,
                           CRYPTPROTECT_UI_FORBIDDEN, &output)
        : CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                             CRYPTPROTECT_UI_FORBIDDEN, &output);
    if (!ok)
        throw std::runtime_error("DPAPI could not process the Wireless Dock identity");
    const auto release = qScopeGuard([&] {
        SecureZeroMemory(output.pbData, output.cbData);
        LocalFree(output.pbData);
    });
    return QByteArray(reinterpret_cast<const char*>(output.pbData), output.cbData);
}

QByteArray persistent(const QString& account) {
    const auto base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const QString dir = base + QStringLiteral("/identities");
    if (base.isEmpty() || !QDir().mkpath(dir))
        throw std::runtime_error("Cannot open Wireless Dock identity folder");
    const auto name = QCryptographicHash::hash(account.toUtf8(), QCryptographicHash::Sha256).toHex();
    const QString path = dir + "/" + QString::fromLatin1(name) + ".dpapi";
    QLockFile lock(path + ".lock");
    if (!lock.tryLock(5000))
        throw std::runtime_error("Wireless Dock identity is busy");
    QFile file(path);
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > 65536)
            throw std::runtime_error("Cannot read protected identity");
        auto bytes = file.read(65536);
        return dpapi(bytes, false);
    }
    auto data = generate();
    const auto wipe = qScopeGuard([&] { OPENSSL_cleanse(data.data(), data.size()); });
    const auto bytes = dpapi(data, true);
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit())
        throw std::runtime_error("Cannot store protected identity");
    return QByteArray(data.constData(), data.size());
}
#else
QByteArray persistent(const QString&) {
    throw std::runtime_error("Persistent identities require macOS or Windows");
}
#endif

} // namespace

Identity loadIdentity(const QString& account, bool ephemeral) {
    if (account.isEmpty() || account.size() > 128 || account.contains(QChar::Null))
        throw std::runtime_error("Invalid Wireless Dock identity account");
    auto data = ephemeral ? generate() : persistent(account);
    const auto wipe = qScopeGuard([&] { OPENSSL_cleanse(data.data(), data.size()); });
    return decode(data);
}

} // namespace wd::pairing
