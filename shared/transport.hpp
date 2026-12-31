// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <wd/pairing.hpp>
#include <DockWire.h>
#include "display_roles.hpp"
#include <QSslSocket>
#include <QTcpServer>
#include <QPointer>
#include <QJsonObject>
#include <QJsonArray>
#include <QDeadlineTimer>
#include <QTimer>
#include <QElapsedTimer>
#include <QSettings>
#include <QHostAddress>
#include <QDateTime>
#include <functional>
#include <array>

namespace wd {
constexpr quint16 Port=49829;
static_assert(WD_TRACKS == maxDisplayTracks);
constexpr int CoordinateLimit=65535;
constexpr bool validOrigin(int x,int y) {
    return x>=-CoordinateLimit && x<=CoordinateLimit && y>=-CoordinateLimit && y<=CoordinateLimit;
}
// Capture starts sequentially. Preserve the existing deadline for 1–3 screens.
constexpr int startupTimeoutMs(int tracks){
    return 30000 + (tracks>3 ? tracks-3 : 0)*1000;
}
using Frame=WD_FRAME;
qint64 nowUs();
QByteArray json(const QJsonObject& o);
QJsonObject object(const QByteArray& data);
QString codecName(int codec);
QString validateProfile(const QJsonObject& config);
QJsonObject requestedProfile(const QVariantMap& config);

class Link final : public QObject {
    Q_OBJECT
public:
    explicit Link(const pairing::Identity& id, QObject* parent);
    void dial(QString host, quint16 port);
    void accept(qintptr descriptor);
    bool send(int type, const QByteArray& data={}, int track=0, quint64 pts=0, bool key=false);
    void end(const QString& why={}, bool graceful=false);
    QByteArray fingerprint() const;
    QSslCertificate cert() const { return socket.peerCertificate(); }
    QString address() const { return socket.peerAddress().toString(); }
    quint16 localPort() const { return socket.localPort(); }
    qintptr socketDescriptor() const { return socket.socketDescriptor(); }
    qint64 plaintextPending() const { return socket.bytesToWrite(); }
    qint64 pending() const { return socket.bytesToWrite()+socket.encryptedBytesToWrite(); }
    // One notification once the media backlog is within budget.
    void notifyWhenDrained(qint64 limit);
    void arm(int timeoutMs=4000);
    bool open() const { return !ended && socket.isEncrypted(); }
signals:
    void connected();
    void received(wd::Frame header,QByteArray payload);
    void drained();
    void closed(QString detail);
private:
    QSslSocket socket;
    QTimer watchdog;
    qint64 drainLimit=-1;
    quint32 seqIn=0,seqOut=0;
    bool ended=false,reading=false,gracefulClose=false;
    void closeSocket();
    void read();
};

class Listener final : public QTcpServer {
public:
    std::function<void(qintptr)> handle;
    void incomingConnection(qintptr fd) override { handle(fd); }
};
}
