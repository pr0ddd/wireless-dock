// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QByteArray>
#include <QString>
#include <QUrl>

namespace wd::updates {
enum class Status { Invalid, Current, Available };
struct Asset {
    QString name;
    qint64 size = 0;
    QByteArray digest;
};
struct Release {
    Status status = Status::Invalid;
    QString version;
    QString tag;
    Asset mac, windows, sums, signature;
    QUrl url(const Asset& asset) const;
};
QUrl latest();
QUrl releases();
Release parseRelease(const QByteArray& response, const QString& installed);
bool verifyPair(const Release& release, const QByteArray& sums, const QByteArray& signature,
                const QByteArray& publicKey);
bool permittedRedirect(const QUrl& url);
}
