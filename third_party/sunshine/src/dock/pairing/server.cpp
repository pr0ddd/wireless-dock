// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Sunshine src/nvhttp.cpp, getservercert through clientpairingsecret.
// State belongs to a single TLS connection instead of the global HTTP session map.
#include "../../crypto.h"
#include "validation.hpp"
#include <QHash>
#include <cstring>

namespace wd::pairing {
namespace {

using Query = QHash<QByteArray, QByteArray>;

void require(bool ok) {
    if (!ok)
        throw std::runtime_error("Sunshine pairing failed");
}

Query parseQuery(const QByteArray& incoming) {
    require(incoming.size() <= 16384 && incoming.count('&') <= 6);
    Query args;
    for (const auto& pair : incoming.split('&')) {
        const auto sep = pair.indexOf('=');
        const auto name = pair.left(sep);
        require(sep > 0 && !args.contains(name) && sep + 1 < pair.size());
        args.insert(name, pair.mid(sep + 1));
    }
    require(args.value("devicename") == "WirelessDock" && args.value("updateState") == "1");
    return args;
}

QByteArray hexField(const Query& args, const char* name, qsizetype size) {
    const auto value = args.value(name);
    require(value.size() == size * 2);
    const auto bytes = QByteArray::fromHex(value);
    require(bytes.size() == size);
    return bytes;
}

QByteArray response(const QByteArray& name = {}, const QByteArray& data = {}) {
    QByteArray xml("<root status_code=\"200\"><paired>1</paired>");
    if (!name.isEmpty())
        xml += "<" + name + ">" + data.toHex() + "</" + name + ">";
    return xml + "</root>";
}

std::string random16() {
    std::string bytes(16, 0);
    require(RAND_bytes(reinterpret_cast<unsigned char*>(bytes.data()), 16) == 1);
    return bytes;
}

template<class Container>
std::string_view view(const Container& data) {
    return {reinterpret_cast<const char*>(data.data()), static_cast<size_t>(data.size())};
}

} // namespace

struct Server::State {
    enum Phase { Cert, ClientChallenge, ServerResponse, ClientSecret, PairChallenge } phase = Cert;
    QByteArray pin;
    QByteArray localPem;
    QByteArray peerPem;
    QByteArray clientId;
    crypto::x509_t localCert;
    crypto::x509_t peerCert;
    crypto::pkey_t key;
    crypto::cipher::ecb_t cipher;
    std::string secret;
    std::string challenge;
    std::vector<uint8_t> clientHash;

    ~State() {
        OPENSSL_cleanse(pin.data(), pin.size());
        OPENSSL_cleanse(secret.data(), secret.size());
        OPENSSL_cleanse(challenge.data(), challenge.size());
        OPENSSL_cleanse(clientHash.data(), clientHash.size());
        OPENSSL_cleanse(cipher.key.data(), cipher.key.size());
    }

    Step handle(const Query& args) {
        const auto id = hexField(args, "uniqueid", 8);
        hexField(args, "uuid", 16);
        require(args.size() == (phase == Cert ? 7 : 5));
        if (phase != Cert)
            require(id == clientId);

        switch (phase) {
        case Cert: {
            require(args.value("phrase") == "getservercert");
            require(hexField(args, "clientcert", peerPem.size()) == peerPem);
            clientId = id;
            const auto saltBytes = hexField(args, "salt", 16);
            std::array<uint8_t, 16> salt{};
            std::memcpy(salt.data(), saltBytes.constData(), salt.size());
            auto aes = crypto::gen_aes_key(salt, view(pin));
            OPENSSL_cleanse(pin.data(), pin.size());
            cipher = crypto::cipher::ecb_t(aes, false);
            OPENSSL_cleanse(aes.data(), aes.size());
            require(cipher.encrypt_ctx && cipher.decrypt_ctx);
            phase = ClientChallenge;
            return {response("plaincert", localPem), false};
        }
        case ClientChallenge: {
            std::vector<uint8_t> clientChallenge;
            require(cipher.decrypt(view(hexField(args, "clientchallenge", 16)), clientChallenge) == 0);
            secret = random16();
            challenge = random16();
            std::string material(view(clientChallenge));
            material.append(crypto::signature(localCert)).append(secret);
            std::string plain(view(crypto::hash(material)));
            plain += challenge;
            std::vector<uint8_t> encrypted;
            require(cipher.encrypt(plain, encrypted) == 0);
            phase = ServerResponse;
            return {response("challengeresponse", QByteArray(view(encrypted).data(), encrypted.size())), false};
        }
        case ServerResponse: {
            require(cipher.decrypt(view(hexField(args, "serverchallengeresp", 32)), clientHash) == 0);
            const auto signature = crypto::sign256(key, secret);
            require(!signature.empty());
            const auto proof = QByteArray::fromStdString(secret) + QByteArray(view(signature).data(), signature.size());
            phase = ClientSecret;
            return {response("pairingsecret", proof), false};
        }
        case ClientSecret: {
            const auto keySize = EVP_PKEY_size(X509_get0_pubkey(peerCert.get()));
            require(keySize > 0);
            const auto proof = hexField(args, "clientpairingsecret", 16 + keySize);
            const auto clientSecret = view(proof).substr(0, 16);
            const auto signature = view(proof).substr(16);
            std::string material(challenge);
            material.append(crypto::signature(peerCert)).append(clientSecret);
            const auto hash = crypto::hash(material);
            require(clientHash.size() == hash.size() && CRYPTO_memcmp(hash.data(), clientHash.data(), hash.size()) == 0);
            require(crypto::verify256(peerCert, clientSecret, signature));
            phase = PairChallenge;
            return {response(), false};
        }
        case PairChallenge:
            require(args.value("phrase") == "pairchallenge");
            return {response(), true};
        }
        throw std::runtime_error("Invalid Sunshine pairing state");
    }
};

Server::Server(const Identity& local, const QSslCertificate& tlsPeer, const QString& pin)
    : state_(std::make_unique<State>()) {
    detail::validate(local, tlsPeer, pin);
    auto& s = *state_;
    s.localPem = local.cert.toPem();
    s.peerPem = tlsPeer.toPem();
    s.localCert = crypto::x509(view(s.localPem));
    s.peerCert = crypto::x509(view(s.peerPem));
    auto key = local.key.toPem();
    s.key = crypto::pkey(view(key));
    OPENSSL_cleanse(key.data(), key.size());
    require(s.localCert && s.peerCert && s.key && X509_check_private_key(s.localCert.get(), s.key.get()) == 1);
    s.pin = pin.toLatin1();
}

Server::~Server() = default;

Step Server::next(const QByteArray& incoming) {
    auto state = std::move(state_);
    require(state != nullptr);
    auto result = state->handle(parseQuery(incoming));
    if (!result.paired)
        state_ = std::move(state);
    return result;
}

} // namespace wd::pairing
