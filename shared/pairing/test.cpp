// SPDX-License-Identifier: GPL-3.0-only
#include <wd/pairing.hpp>
#include <QCoreApplication>
#include <QSslSocket>
#include <iostream>
#include <stdexcept>

using namespace wd::pairing;

namespace {
void check(bool condition, const char* message) {
    if (!condition)
        throw std::logic_error(message);
}

template<class Action>
void expectRejection(Action action, const char* message) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::logic_error(message);
}

void roundTrip(const Identity& host, const Identity& user, const QString& pin) {
    Client client(user, host.cert, pin);
    Server server(host, user.cert, pin);
    auto request = client.next();
    for (int i = 0; i < 5; ++i) {
        check(!request.paired && !request.message.isEmpty(), "client completed too early");
        const auto reply = server.next(request.message);
        check(reply.paired == (i == 4) && !reply.message.isEmpty(), "invalid server state");
        request = client.next(reply.message);
    }
    check(request.paired && request.message.isEmpty(), "failed final server confirmation");
    expectRejection([&] { server.next(); }, "server finished twice");
    expectRejection([&] { client.next(); }, "client finished twice");
}

void negativeCases(const Identity& host, const Identity& user) {
    const QString pin = QStringLiteral("0003"); // Leading zeros must survive the round trip.
    expectRejection([&] { Server server(host, user.cert, QStringLiteral("123")); }, "short PIN accepted");
    expectRejection([&] { Client client(user, host.cert, QStringLiteral("abcd")); }, "non-digits accepted");
    expectRejection([&] { Client client(user, QSslCertificate(), pin); }, "missing peer accepted");
    expectRejection([&] { Server server(host, host.cert, pin); }, "own identity accepted as peer");

    {
        Server server(host, user.cert, pin);
        Client client(user, host.cert, QStringLiteral("0004"));
        auto request = client.next();
        for (int i = 0; i < 2; ++i)
            request = client.next(server.next(request.message).message);
        const auto response = server.next(request.message);
        check(!response.paired, "wrong PIN trusted by server");
        expectRejection([&] { client.next(response.message); }, "wrong PIN trusted by client");
        expectRejection([&] { client.next(); }, "client continued after failure");
    }
    {
        Server server(host, user.cert, pin);
        Client client(user, host.cert, pin);
        auto request = client.next();
        server.next(request.message);
        expectRejection([&] { server.next(request.message); }, "repeated step accepted");
        expectRejection([&] { server.next(request.message); }, "server continued after failure");
    }
    {
        Server server(host, user.cert, pin);
        Client client(user, host.cert, pin);
        const auto request = client.next();
        expectRejection([&] { server.next(request.message + "&uuid=00"); }, "duplicate field accepted");
    }
    {
        Server server(host, user.cert, pin);
        Client client(user, host.cert, pin);
        auto request = client.next();
        for (int i = 0; i < 3; ++i)
            request = client.next(server.next(request.message).message);
        auto& byte = request.message[request.message.size() - 1];
        byte = byte == '0' ? '1' : '0';
        expectRejection([&] { server.next(request.message); }, "invalid client proof accepted");
    }
    {
        const auto unrelated = loadIdentity("third", true);
        Server server(host, unrelated.cert, pin);
        Client client(user, host.cert, pin);
        const auto request = client.next();
        expectRejection([&] { server.next(request.message); }, "unbound client certificate accepted");
        Server correctServer(host, user.cert, pin);
        Client wrongHost(user, unrelated.cert, pin);
        const auto reply = correctServer.next(wrongHost.next().message);
        expectRejection([&] { wrongHost.next(reply.message); }, "unbound server certificate accepted");
    }
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QSslSocket::setActiveBackend(QStringLiteral("openssl"));
        check(QSslSocket::activeBackend() == "openssl", "Qt OpenSSL TLS plugin required");
        const auto host = loadIdentity("host", true);
        const auto user = loadIdentity("client", true);
        roundTrip(host, user, generatePin());
        roundTrip(host, user, QStringLiteral("0003"));
        negativeCases(host, user);
        std::cout << "Wireless Dock pairing passed (ephemeral identities)\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
