// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "transport.hpp"
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

namespace wd {
// Opt-in host diagnostic. Sample only our own connected video sockets.
// No frame contents, peer names, credentials or application titles.
class QueueTrace {
    QFile file;
    qint64 start=-1;
    bool compare;
public:
    explicit QueueTrace(bool enableComparison):compare(enableComparison) {
        const QDir root(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
        if(!root.mkpath(".")) return;
        file.setFileName(root.filePath(QString("video-queue-%1.csv").arg(QDateTime::currentMSecsSinceEpoch())));
        if(!file.open(QIODevice::NewOnly|QIODevice::WriteOnly)) return;
        file.write("utcMs,us,track,pts,bytes,key,handoffUs,pending,plain,budget,strict,skip,tcpValid,kernel,cwnd,window,srttMs,rttMs,retransmit,tx,flags\n");
    }

    bool strict(qint64 now) {
        if(start<0) start=now;
        // A single, bounded A/B run. Only the overflow decision changes.
        return file.isOpen() && compare && now-start<90000000;
    }

    void record(const Link& link,int track,qint64 now,qint64 encodedAt,quint64 pts,
                qsizetype size,bool key,qint64 pending,qint64 budget,bool strictMode,int reason) {
        if(!file.isOpen()) return;
        if(now-start>=900000000 || file.pos()>=32*1024*1024){
            file.close();
            return;
        }
        tcp_connection_info info{};
        socklen_t len=sizeof(info);
        const bool ok=getsockopt(int(link.socketDescriptor()),IPPROTO_TCP,TCP_CONNECTION_INFO,&info,&len)==0;
        const qint64 values[]={QDateTime::currentMSecsSinceEpoch(),now,track,qint64(pts),size,key,
            now-encodedAt,pending,link.plaintextPending(),budget,strictMode,reason,ok,
            info.tcpi_snd_sbbytes,info.tcpi_snd_cwnd,info.tcpi_snd_wnd,info.tcpi_srtt,info.tcpi_rttcur,
            qint64(info.tcpi_txretransmitbytes),qint64(info.tcpi_txbytes),info.tcpi_flags};
        QByteArray row;
        row.reserve(256);
        for(const auto v:values){
            if(!row.isEmpty()) row+=',';
            row+=QByteArray::number(v);
        }
        row+='\n';
        if(file.write(row)!=row.size()) file.close();
    }
};
}
