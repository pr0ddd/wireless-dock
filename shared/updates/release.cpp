// SPDX-License-Identifier: GPL-3.0-only
#include "release.hpp"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QVersionNumber>
#include <openssl/evp.h>
#include <memory>

namespace wd::updates {
QUrl latest() { return QUrl("https://api.github.com/repos/pr0ddd/wireless-dock/releases/latest"); }
QUrl releases() { return QUrl("https://github.com/pr0ddd/wireless-dock/releases"); }
QUrl Release::url(const Asset& asset) const {
    return QUrl(releases().toString() + "/download/" + tag + "/" + asset.name);
}

bool permittedRedirect(const QUrl& url) {
    return url.isValid() && url.scheme() == "https" && url.userInfo().isEmpty() &&
           url.port(443) == 443 && (url.host() == "release-assets.githubusercontent.com" ||
                                    url.host() == "objects.githubusercontent.com");
}

Release parseRelease(const QByteArray& response, const QString& installed) {
    const auto json = QJsonDocument::fromJson(response).object();
    const auto tag = json.value("tag_name").toString();
    static const QRegularExpression product(R"(^v(0|[1-9]\d{0,4})\.(0|[1-9]\d{0,4})\.(0|[1-9]\d{0,4})\z)");
    static const QRegularExpression build(R"(^[1-9]\d{0,3}\z)");
    const auto parts = installed.split('+');
    if (parts.size() != 2 || !product.match("v" + parts[0]).hasMatch() ||
        !build.match(parts[1]).hasMatch() || !product.match(tag).hasMatch() ||
        json.value("draft").toBool(true) || json.value("prerelease").toBool(true) ||
        json.value("html_url").toString() != releases().toString() + "/tag/" + tag) return {};
    Release out;
    out.tag = tag;
    const auto next = tag.mid(1);
    if (QVersionNumber::fromString(next) <= QVersionNumber::fromString(parts[0])) {
        out.status = Status::Current;
        return out;
    }
    const auto list = json.value("assets").toArray();
    const QString prefix = "WirelessDock-Host-" + next + "-";
    const QString suffix = "-arm64.dmg";
    QString number;
    for (const auto& entry : list) {
        const auto name = entry.toObject().value("name").toString();
        if (!name.startsWith(prefix) || !name.endsWith(suffix)) continue;
        if (!number.isEmpty()) return {};
        number = name.mid(prefix.size(), name.size() - prefix.size() - suffix.size());
        if (!build.match(number).hasMatch()) return {};
    }
    if (number.toInt() <= parts[1].toInt()) return {};
    out.mac.name = prefix + number + suffix;
    out.windows.name = "WirelessDockSetup-" + next + "-" + number + "-x64.exe";
    out.sums.name = "SHA256SUMS";
    out.signature.name = "SHA256SUMS.sig";
    static const QRegularExpression sha(R"(^sha256:([a-f0-9]{64})\z)");
    for (Asset* asset : {&out.mac, &out.windows, &out.sums, &out.signature}) {
        for (const auto& entry : list) {
            const auto row = entry.toObject();
            if (row.value("name").toString() != asset->name) continue;
            const auto match = sha.match(row.value("digest").toString());
            if (asset->size || !match.hasMatch() || row.value("state").toString() != "uploaded" ||
                row.value("browser_download_url").toString() != out.url(*asset).toString()) return {};
            asset->size = row.value("size").toInteger();
            if (asset->size <= 0 || asset->size > 256 * 1024 * 1024) return {};
            asset->digest = QByteArray::fromHex(match.captured(1).toLatin1());
        }
        if (!asset->size && asset != &out.signature) return {};
    }
    if (out.sums.size > 32768 || (out.signature.size && out.signature.size != 64)) return {};
    out.version = next + '+' + number;
    out.status = Status::Available;
    return out;
}

bool verifyPair(const Release& release, const QByteArray& sums, const QByteArray& signature,
                const QByteArray& publicKey) {
    if (release.status != Status::Available || publicKey.size() != 32 || signature.size() != 64 ||
        sums.size() != release.sums.size || signature.size() != release.signature.size ||
        QCryptographicHash::hash(sums, QCryptographicHash::Sha256) != release.sums.digest ||
        QCryptographicHash::hash(signature, QCryptographicHash::Sha256) != release.signature.digest)
        return false;
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr,
            reinterpret_cast<const unsigned char*>(publicKey.constData()), publicKey.size()), EVP_PKEY_free);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!key || !ctx || EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr, key.get()) != 1 ||
        EVP_DigestVerify(ctx.get(), reinterpret_cast<const unsigned char*>(signature.constData()),
                         signature.size(), reinterpret_cast<const unsigned char*>(sums.constData()),
                         sums.size()) != 1) return false;
    const auto lines = sums.split('\n');
    for (const auto& file : {release.mac, release.windows}) {
        const auto suffix = "  " + file.name.toUtf8();
        int count = 0;
        for (const auto& line : lines) {
            if (!line.endsWith(suffix)) continue;
            if (line != file.digest.toHex() + suffix) return false;
            ++count;
        }
        if (count != 1) return false;
    }
    return true;
}
}
