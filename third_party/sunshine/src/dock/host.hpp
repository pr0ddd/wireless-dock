// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "transport.hpp"
#include "workspace.hpp"
#include "video_backpressure.hpp"
#include <wd/displays.hpp>
#include <wd/input.hpp>
#include <wd/edges.hpp>
#include <wd/brightness.hpp>
#include <wd_capture.hpp>
#include <QThread>
#include <QUdpSocket>
#include <atomic>

namespace wd {
class QueueTrace;
class Host final : public QObject {
    Q_OBJECT
public:
    explicit Host(bool probe, const QString& identityAccount = QStringLiteral("host"));
    ~Host() override;
    bool listen(QHostAddress peer={});
    QHostAddress allowed;
    quint16 port() const { return listener.serverPort(); }
    void submitPin(QString pin);
    void shutdown();
    void revoke();
    void undock();
    void setEdgeTransitions(bool enabled);
    void setBrightnessKeys(bool enabled);
    bool brightnessReady() const { return keysActive; }
    bool borrowedCenter=false, betterDisplay=false, viewOnly=false, useExisting=false, autoPlacement=false;
    int maxFps=240;
    bool active() const {return control!=nullptr;}
    bool hasPanel() const {return panelLink && panelLink->open();}
    bool sendPanel(QJsonObject message);
    const std::vector<ActiveDisplay>& activeScreens() const { return screens; }
    std::vector<ActiveDisplay> outputs() const;
    void setStreamCursor(int track,bool visible,qint64 turn);
    bool sendDesk(const QJsonObject& message);
    QStringList trusted() const {return pins;}
signals:
    void streamCursorHidden(qint64 turn,bool applied);
    void workspaceChanged(QVector<desk::Tile> tiles);
    void deskMessage(QJsonObject message);
    void panelAvailable(bool);
    void panelMessage(QJsonObject message);
    void status(QString);
    void pinRequested(QString address);
    void pairingDone();
    void displaysChanged(QStringList);
    void streamFormatsChanged(QVariantMap formats);
    void readyForTest();
    void layoutChanged(QString message);
    void brightnessChanged(QString role,int percent);
    void brightnessReadyChanged(bool active);
private:
    struct Track {
        QPointer<Link> link;
        std::shared_ptr<capture::Stream> stream;
        // A callback belongs to one encoder, not to an array position.
        // Only the GUI thread resolves or changes the slot.
        struct Pending {
            std::atomic<int> count{0}, discarded{0};
            int slot=-1;
        };
        std::shared_ptr<Pending> queued;
        capture::Stats last{};
        bool waiting=false;
        int display=-1;
        uint32_t displayId=0;
        bool native=false, audio=false;
        bool cursorHidden = false;  ///< Hide request owned by the active workspace crossing.
        QString issue;
        int channel=-1;
        bool needsLink() const { return !native && issue.isEmpty() && !link; }
        int brightness=-1;
        quint64 callbackDrops=0, backlogDrops=0, keyWaitDrops=0;
        quint64 sent=0, previousSent=0;
        qint64 lastIdr=0;
        quint32 bps=0;
        int fps=0;
        VideoBackpressure pressure;
        bool refreshScheduled=false;
        qint64 peakPending=0;
        int overBudget=0, refreshes=0;
    };
    void incoming(qintptr fd);
    void receive(Link* from,Frame h,const QByteArray& data);
    void fail(Link* from,QString reason);
    void schedule(QString reason,bool grace);
    void begin(QJsonObject request);
    /**
     * @brief Apply a validated profile once outgoing captures are stopped.
     * @param request Negotiated control settings and track descriptions.
     * @param specs Virtual displays in WindowServer order.
     * @param plan Mapping between track slots and virtual displays.
     * @param isolate True when both peers can recover a single failed track.
     */
    void applyDisplays(QJsonObject request, std::vector<DisplaySpec> specs, desk::Plan plan, bool isolate);
    /**
     * @brief Verify the actual WindowServer positions and the display owning a hidden cursor.
     * @param macWidth Current built-in panel width.
     * @param macHeight Current built-in panel height.
     * @return True when the current routes remain valid after a mode change.
     */
    bool samePlacement(int macWidth, int macHeight) const;
    /**
     * @brief Release the current input owners before changing their mapping.
     */
    void suspendInput();
    void retire(Track& track);
    void disableTrack(int slot, QString why);
    void updateRate(int slot, quint32 bps);
    void publishDisplays();
    void setTrackAudio(Track& track, bool enabled);
    void startTrack(int slot, bool sound);
    void play();
    void report(QJsonObject extra={});
    void queueDisplayChange();
    void displayChanged();
    void refreshEdges();
    void refreshBrightness();
    bool brightnessStep(int direction);
    void closeSession(QString reason,bool grace=false);
    void restore();
    void forceIdr(int index);
    std::unique_ptr<QueueTrace> queueTrace;
    void postVideo(int i,QByteArray bytes,quint64 pts,bool key,qint64 encodedAt);
    void postAudio(QByteArray bytes,quint64 pts);
    bool probe,transition=false,ending=false,authorized=false,playing=false,closing=false;
    bool updating=false,displayChangeQueued=false;
    bool retainingInput = false;  ///< Both peers keep the same routing during this update.
    bool automaticCodec = false;  ///< Avoid opening a probe encoder while automatic streams are running.
    QJsonObject inputMap;  ///< Logical destinations before WindowServer placement.
    pairing::Identity identity;
    std::unique_ptr<pairing::Server> pair;
    QStringList pins;
    Listener listener;
    QUdpSocket discovery;
    QTimer grace,stats;
    QSet<Link*> pending;
    QPointer<Link> control;
    QPointer<Link> panelLink;
    QByteArray token,owner;
    QJsonObject cfg;
    int generation=0,graceMs=0;
    qint64 pairAfter=0,statsTime=0;
    DisplayManager displays;
    std::vector<DisplaySpec> requestedDisplays;
    std::vector<ActiveDisplay> screens;
    std::vector<Track> tracks;
    std::shared_ptr<std::atomic_bool> cancelStart;
    input::Host input;
    input::EdgeBridge edges;
    input::BrightnessKeys brightnessKeys;
    bool allowBrightness=false,keysActive=false;
    bool edgeEnabled=false;
    QThread worker;
    QObject* executor;
};
}
