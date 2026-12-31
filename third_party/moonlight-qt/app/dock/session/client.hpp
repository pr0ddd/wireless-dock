// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "transport.hpp"
#include <wd/input.hpp>
#include <wd_render.hpp>
#include <QUdpSocket>
#include <QScreen>

namespace wd {
class Client final:public QObject {
    Q_OBJECT
public:
    explicit Client(bool test=false,bool show=false);
    ~Client() override;
    void start(QVariantMap settings,bool manual);
    void stop(bool graceful=true);
    void forget();
    void toggle();
    void configure(QVariantMap settings);
    bool supportsUpdates() const;
    bool applying() const { return updating; }
    void updateSession(const QVariantMap& options);
    void setBitrates(const QVariantMap& options);
    bool active() const {return control || search.isActive();}
    bool trusted() const {return !peer.isEmpty();}
    bool recognizes(const QByteArray& beacon) const {
        return trusted() && beacon=="WD01!"+peer;
    }
    bool sendDesk(const QJsonObject& message);
    bool running() const {return playing;}
    bool verified() const;
    QString summary() const;
    int screenCount() const { return int(tracks.size()); }
    QScreen* outputScreen(int index) const { return tracks.at(index).output; }
    QWindow* streamWindow(int index) const {
        const auto& video=tracks.at(index).video;
        return controlled && cfg["viewOnly"].toBool() && video ? video->window() : nullptr;
    }
    QString screenRole(int index) const { return tracks.at(index).role; }
    void setBrightnessState(int index, int percent);
    void openPanel(const QString& address,quint16 port);
    bool panelActive() const {return panelLink!=nullptr;}
    bool panelReady() const {return panelLink && panelConnected;}
    QString currentAddress() const {return playing && control ? control->address() : QString();}
    QString panelAddress() const { return panelReady() ? panelLink->address() : QString(); }
    bool sendPanel(QJsonObject message);
    void closePanel();
signals:
    void deskMessage(QJsonObject message);
    void deskReleased();
    void presentationChanged(bool visible);
    void panelAvailable(bool);
    void panelMessage(QJsonObject message);
    void status(QString);
    void pin(QString);
    void online();
    void applied(QString problem);
    void issuesChanged(QVariantMap);
    void laptopSize(int width,int height);
    void offline(QString,bool retry);
    void stats(QString);
    void measured(QJsonObject report);
    void brightnessStep(int track, int step);
    void screensReleased();
    void selectedOutputRemoved();
    void shortcut(wd::input::Action);
private Q_SLOTS:
    void outputRemoved(QScreen* removed);
private:
    struct Track{
        QPointer<Link> link;
        std::unique_ptr<render::Video> video;
        QString role;
        QString issue;
        QPointer<QScreen> output;
        int angle=0;
        int area=-1;
        int brightness=-1;
        bool hidpi=false,requestKey=false,awaitingScreen=false;
        render::Stats previous{};
        QJsonObject remote;
        int target=0;
        quint64 hostDrops=0;
        QJsonObject previousHostSources;
        qint64 arrival=0;
        double jitter=-1;
        quint64 prevPts=0;
        double extraMs=0, gapMs=0, ptsGapMs=0;
        int bursts=0;
    };
    void dial(QString host);
    void request();
    void receive(Frame h,QByteArray bytes);
    void suspendInput();
    void finishUpdate(const QString& error);
    void prepare(QJsonObject ready);
    void syncAudio(const QVariantMap& options);
    void publishIssues();
    void bindVideo(int slot,const QByteArray& token);
    Track* byLink(Link* link);
    void videoError(const QString& role,QString why);
    void publish();
    void quit(QString error,bool retry=false);
    void release();
    bool probe,preview,manual=false,closing=false,playing=false,controlled=false,ending=false;
    bool updating=false, awaitingReady=false, retainingInput=false;
    int generation=0;
    qint64 prevReport=0;
    qint64 lastPing=0,maxPingGap=0;
    double peakRtt=-1;
    quint64 audioFrames=0;
    double rtt=-1;
    pairing::Identity identity;
    QByteArray peer;
    std::unique_ptr<pairing::Client> pair;
    std::unique_ptr<input::Client> keyboard;
    std::vector<input::Screen> areas;
    std::unique_ptr<render::Audio> audio;
    QByteArray audioDevice;
    QString audioIssue;
    QPointer<Link> control;
    QPointer<Link> panelLink;
    bool panelConnected=false;
    QTimer panelHeartbeat;
    QTimer search,ping;
    QUdpSocket udp;
    QVariantMap settings;
    QVariantMap proposed;
    QJsonObject cfg;
    std::vector<Track> tracks;
};
}
