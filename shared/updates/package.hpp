// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "release.hpp"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>

namespace wd::updates {
class Package {
    QSaveFile output;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    Asset expected;
    qint64 received = 0;
public:
    Package(const QString& path, const Asset& asset) : output(path), expected(asset) {}
    bool open() {
        const QFileInfo target(output.fileName());
        return !target.filePath().isEmpty() && !target.isSymLink() &&
               QDir().mkpath(target.absolutePath()) && output.open(QIODevice::WriteOnly);
    }
    bool write(const QByteArray& chunk) {
        if (chunk.size() > expected.size - received || output.write(chunk) != chunk.size()) return false;
        hash.addData(chunk);
        received += chunk.size();
        return true;
    }
    bool commit() {
        return received == expected.size && hash.result() == expected.digest && output.commit();
    }
};
}
