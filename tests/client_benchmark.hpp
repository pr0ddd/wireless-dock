// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../windows-client/rate_study.hpp"
#include "client.hpp"
#include <wd_ui.hpp>
#include <QFile>
#include <QTimer>

namespace wd::benchmark {
inline void prepareProfile(ui::Panel& panel, const QStringList& args) {
    constexpr int textCenterBps=150000000;
    constexpr int textSideBps=75000000;
    // Create a separate comparison profile without modifying the current one.
    if(args.contains("--try-444")){
        const bool hidpi=args.contains("--hidpi");
        const QString name=hidpi ? "HEVC 4:4:4 + HiDPI" : "HEVC 4:4:4";
        if(panel.profiles().contains(name)) panel.selectProfile(name);
        else {
            if(!panel.saveAs(name)) throw std::runtime_error("Cannot create 4:4:4 comparison profile");
            panel.change("codec",2);
            const auto monitors=panel.draft()["monitors"].toList();
            for(int i=0;i<monitors.size();++i){
                const auto row=monitors[i].toMap();
                const bool center=row["role"].toString()=="center";
                if(center){
                    panel.edit(i,"yuv444",true);
                    panel.edit(i,"hidpi",hidpi);
                }
                panel.edit(i,"bitrate",qMax(center ? textCenterBps : textSideBps,row["bitrate"].toInt()));
            }
        }
        if(!panel.apply()) throw std::runtime_error("Cannot apply 4:4:4 comparison profile");
    }
}

class Session {
    RateStudy study;
    QFile studyLog;
    QTimer studyLimit;
public:
    Session(Client& client, ui::Panel& panel, const QString& root, const QStringList& args)
        : studyLog(root + "/rate-study.jsonl") {
        auto trace=[](const QString& s){ qInfo().noquote() << s; };
        if(args.contains("--measure-fps")){
            QObject::connect(&client,&Client::stats,&panel,[trace,remaining=30](QString report) mutable {
                if(remaining<=0) return;
                QStringList fps;
                for(const auto& line:report.split('\n')) if(line.startsWith("FPS ")) fps<<line.simplified();
                if(!fps.isEmpty()){ trace("Measured "+fps.join(" | ")); --remaining; }
            });
        }
        studyLimit.setSingleShot(true);
        if(args.contains("--rate-study") && args.contains("--connect") &&
           study.begin(panel.settings())){
            if(!studyLog.open(QIODevice::Truncate|QIODevice::WriteOnly)) study.active=false;
            auto finishStudy=[this,&panel,&client,trace]{
                if(!study.active) return;
                study.active=false;
                client.setBitrates(panel.settings());
                studyLog.close();
                trace("Rate study stopped, using saved profile");
            };
            QObject::connect(&client,&Client::screensReleased,&studyLog,finishStudy);
            QObject::connect(&panel,&ui::Panel::applyRequested,&studyLog,finishStudy);
            QObject::connect(&panel,&ui::Panel::settingsChanged,&studyLog,finishStudy);
            QObject::connect(&studyLimit,&QTimer::timeout,&studyLog,finishStudy);
            studyLimit.start(115000);
            QObject::connect(&client,&Client::measured,&studyLog,[this,&panel,&client,finishStudy,trace](QJsonObject row){
                if(!study.active) return;
                row["sample"]=study.elapsed;
                row["block"]=study.block();
                row["include"]=study.include();
                row["time"]=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
                const auto data=json(row)+'\n';
                if(studyLog.write(data)!=data.size() || !studyLog.flush()) return finishStudy();
                const auto options=study.next(panel.settings());
                if(!options.isEmpty()) client.setBitrates(options);
                if(!study.active){
                    studyLimit.stop();
                    studyLog.close();
                    trace("Rate study complete, using saved profile");
                }
            });
        }
    }
};
}
