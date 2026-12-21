// SPDX-License-Identifier: GPL-3.0-only
// Transport adapter based on Moonlight Qt app/backend/nvpairingmanager.cpp.
#include "validation.hpp"
#include <Limelight.h>
#include <QCryptographicHash>
#include <openssl/crypto.h>

namespace wd::pairing {

QString generatePin() {
    std::unique_ptr<char, decltype(&LiFreePairingPin)> pin(LiGeneratePairingPin(), LiFreePairingPin);
    if (!pin)
        throw std::runtime_error("Could not generate PIN");
    return QString::fromLatin1(pin.get());
}

struct Client::State {
    std::unique_ptr<PAIRING_CONTEXT, decltype(&LiFreePairingContext)> context{nullptr, LiFreePairingContext};
    QSslCertificate peer;
    int requests = 0;
};

Client::Client(const Identity& local, const QSslCertificate& tlsPeer, const QString& pin)
    : state_(std::make_unique<State>()) {
    detail::validate(local, tlsPeer, pin);
    auto digits = pin.toLatin1();
    auto key = local.key.toPem();
    const auto cert = local.cert.toPem();
    const auto uid = local.cert.digest(QCryptographicHash::Sha256).toHex().left(16);
    PAIRING_CONFIG config{};
    config.pin = digits.constData();
    config.clientCertPem = cert.constData();
    config.clientKeyPem = key.constData();
    config.uniqueId = uid.constData();
    config.clientDeviceName = "WirelessDock";
    config.appVersion = "7.1.431.-1"; // Sunshine's Gen 7 /pair, skip /serverinfo.
    state_->peer = tlsPeer;
    state_->context.reset(LiAllocatePairingContext(&config));
    OPENSSL_cleanse(digits.data(), digits.size());
    OPENSSL_cleanse(key.data(), key.size());
    if (!state_->context)
        throw std::runtime_error("Could not initialize Moonlight pairing");
}

Client::~Client() = default;

Step Client::next(const QByteArray& incoming) {
    // All exceptions terminate this attempt. A /unpair cleanup from common-c
    // simply destroys this TLS-scoped context, never a previously trusted peer.
    auto state = std::move(state_);
    if (!state || incoming.size() > 16384 || (state->requests == 0) != incoming.isEmpty())
        throw std::runtime_error("Invalid pairing response");
    if (state->requests == 1) {
        // Check the identity before sending a challenge. The dock uses canonical
        // XML and PEM (the complete protocol payload travels over this one TLS channel).
        const auto expected = QByteArrayLiteral("<root status_code=\"200\"><paired>1</paired><plaincert>")
            + state->peer.toPem().toHex() + "</plaincert></root>";
        if (incoming != expected)
            throw std::runtime_error("Sunshine certificate does not match TLS");
    }

    PHTTP_REQUEST_DATA data = nullptr;
    auto status = LiNextPairingStep(state->context.get(), &data,
        incoming.isEmpty() ? nullptr : reinterpret_cast<const uint8_t*>(incoming.constData()),
        static_cast<size_t>(incoming.size()));
    std::unique_ptr<HTTP_REQUEST_DATA, decltype(&LiFreeHttpRequestData)> request(data, LiFreeHttpRequestData);

    if (status == LI_PS_OK && state->requests == 5)
        return {{}, true};
    if (status == LI_PS_SEND_REQ && request && QByteArray(request->path) == "/unpair") {
        data = nullptr;
        status = LiNextPairingStep(state->context.get(), &data, nullptr, 0);
        if (data)
            LiFreeHttpRequestData(data);
    }
    if (status == LI_PS_INCORRECT_PIN)
        throw std::runtime_error("Incorrect PIN");
    if (status != LI_PS_SEND_REQ || !request || QByteArray(request->path) != "/pair"
        || !request->query || request->postBody || state->requests >= 5)
        throw std::runtime_error("Moonlight pairing failed");
    if (state->requests == 4 && (!request->useHttps || !request->unverifiedCertPem
        || QSslCertificate(QByteArray(request->unverifiedCertPem)) != state->peer))
        throw std::runtime_error("Missing or invalid TLS pin");
    ++state->requests;
    state_ = std::move(state);
    return {QByteArray(request->query), false};
}

} // namespace wd::pairing
