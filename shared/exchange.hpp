// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QFile>
#include <QJsonObject>
#include <QQueue>
#include <QTemporaryFile>
#include <QTimer>
#include "drop_shelf.hpp"
#include <functional>
#include <memory>

namespace wd::desk {
using Send = std::function<bool(const QJsonObject&)>;
class Exchange final:public QObject {
public:
    explicit Exchange(Send transmit,QString directory={});
    void reset();
    void enable(bool clipboard,bool files);
    void baseline();
    void pushClipboard(bool force=false);
    void sendFiles(const QStringList& paths);
    bool receive(const QJsonObject& message);
    std::function<void(QString)> notify;
    std::function<quint64()> clipboardRevision;
    bool available() const { return allowFiles; }
    static bool validName(const QString& name);
private:
    struct Job {QString path,kind;QByteArray data;};
    void next();
    void step();
    void sent(bool success);
    bool accept(const QJsonObject& m);
    bool finish();
    void clearIncoming();
    QString folder;
    Send send;
    quint64 revision=0;
    bool allowClipboard=false,allowFiles=false,changed=false;
    QQueue<Job> queue;
    Job job;
    QFile source;
    QTimer upload,download,guard;
    QString current,receiving,name,kind;
    std::unique_ptr<QTemporaryFile> file;
    QByteArray buffer;
    qint64 offset=0,total=0,expected=0,written=0;
};
}
