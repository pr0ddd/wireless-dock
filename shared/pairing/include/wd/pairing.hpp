// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QByteArray>
#include <QSslCertificate>
#include <QSslKey>
#include <QString>
#include <memory>

namespace wd::pairing {

struct Identity {
    QSslCertificate cert;
    QSslKey key;
};

// Use different stable accounts for host and client. Ephemeral mode does no disk I/O.
Identity loadIdentity(const QString& account, bool ephemeral = false);
QString generatePin();

struct Step {
    QByteArray message;
    bool paired = false;
};

// One instance per mutually authenticated TLS handshake with provisional peer
// certs. Only trust tlsPeer after paired=true. On exception close the connection,
// discard the attempt and require a fresh PIN. Never log the messages or PIN.
class Client final {
public:
    Client(const Identity& local, const QSslCertificate& tlsPeer, const QString& pin);
    ~Client();
    Step next(const QByteArray& incoming = {}); // First call takes no arguments.
private:
    struct State;
    std::unique_ptr<State> state_;
};

class Server final {
public:
    Server(const Identity& local, const QSslCertificate& tlsPeer, const QString& pin);
    ~Server();
    Step next(const QByteArray& incoming = {}); // Send even the final response.
private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace wd::pairing
