// SPDX-License-Identifier: GPL-3.0-only
#include "mac_discovery.hpp"
#include "client.hpp"
#include <wd_ui.hpp>
#include <QNetworkInterface>
#include <QNetworkDatagram>

namespace wd {
MacDiscovery::MacDiscovery(Client& c, ui::Panel& p, bool background)
    : client(c), panel(p), agent(background) {
    offer.setWindowTitle("Wireless Dock");
    offer.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    offer.setDefaultButton(QMessageBox::No);
    offer.setModal(false);
    discovery.setInterval(4000);
    connect(&discovery, &QTimer::timeout, this, &MacDiscovery::scan);
    connect(&beacon, &QUdpSocket::readyRead, this, &MacDiscovery::receive);
    connect(&offer, &QMessageBox::finished, this, [this](int result) {
        if (result == QMessageBox::Yes && discovery.isActive() && !paused &&
            presence.nearby && client.trusted() && !client.active()) emit accepted();
    });
    connect(&client, &Client::online, this, [this] {
        presence.seen(nowUs() / 1000);
        if (agent) scan();
    });
}

void MacDiscovery::configure() {
    if (agent || panel.settings()["autoConnect"].toBool()) {
        if (!discovery.isActive()) {
            discovery.start();
            scan();
        }
    } else {
        discovery.stop();
        beacon.close();
        offer.hide();
        if (!client.active() && !paused) presence = {};
    }
}

void MacDiscovery::setPaused(bool value) {
    paused = value;
    if (value) offer.hide();
}

void MacDiscovery::scan() {
    if (!client.trusted()) return;
    const auto cfg = panel.settings();
    const auto port = cfg["port"].toUInt();
    if (agent) {
        // A locked desktop still accepts control-plane connect and cancel requests.
        if (client.panelActive()) return;
        auto endpoint = client.currentAddress();
        if (endpoint.isEmpty()) endpoint = cfg["host"].toString().trimmed();
        if (!endpoint.isEmpty()) return client.openPanel(endpoint, port);
    } else if (client.active() || paused) {
        if (client.active()) presence.seen(nowUs() / 1000);
        return;
    }
    if (presence.expire(nowUs() / 1000)) offer.hide();
    if (beacon.state() != QAbstractSocket::BoundState && !beacon.bind(QHostAddress::AnyIPv4, 0)) return;
    for (const auto& iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::CanBroadcast)) continue;
        if (iface.type() != QNetworkInterface::Ethernet && iface.type() != QNetworkInterface::Wifi) continue;
        for (const auto& net : iface.addressEntries()) {
            if (net.ip().protocol() == QAbstractSocket::IPv4Protocol && !net.broadcast().isNull())
                beacon.writeDatagram("WD01?", net.broadcast(), port);
        }
    }
}

void MacDiscovery::receive() {
    while (beacon.hasPendingDatagrams()) {
        const auto packet = beacon.receiveDatagram(100);
        if (!client.recognizes(packet.data())) continue;
        const auto cfg = panel.settings();
        if (packet.senderPort() != cfg["port"].toInt()) continue;
        const auto address = cfg["host"].toString().trimmed();
        const QHostAddress saved(address);
        if (!saved.isNull() && saved != packet.senderAddress()) continue;
        if (agent) {
            if (address.isEmpty()) client.openPanel(packet.senderAddress().toString(), packet.senderPort());
            continue;
        }
        if (!discovery.isActive() || paused || client.active() || !presence.seen(nowUs() / 1000)) continue;
        offer.setText("Your MacBook is on this network. Connect your displays?");
        offer.setInformativeText(panel.profile());
        offer.show();
    }
}
}
