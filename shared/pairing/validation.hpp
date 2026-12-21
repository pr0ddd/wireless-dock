// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <wd/pairing.hpp>
#include <QDateTime>
#include <algorithm>
#include <stdexcept>

namespace wd::pairing::detail {
inline void validate(const Identity& local, const QSslCertificate& peer, const QString& pin) {
    if (pin.size() != 4 || !std::all_of(pin.cbegin(), pin.cend(), [](QChar c) {
        return c >= QChar('0') && c <= QChar('9');
    }))
        throw std::runtime_error("Expected four PIN digits");
    const auto now = QDateTime::currentDateTimeUtc();
    const auto valid = [&now](const QSslCertificate& cert) {
        return !cert.isNull() && cert.effectiveDate().isValid() && now >= cert.effectiveDate()
            && now <= cert.expiryDate() && cert.publicKey().algorithm() == QSsl::Rsa
            && cert.publicKey().length() >= 2048 && cert.publicKey().length() <= 8192;
    };
    if (local.key.isNull() || !valid(local.cert) || !valid(peer) || local.cert == peer)
        throw std::runtime_error("Pairing requires two valid distinct RSA TLS identities");
}
} // namespace wd::pairing::detail
