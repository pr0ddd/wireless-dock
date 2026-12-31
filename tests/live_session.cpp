// SPDX-License-Identifier: GPL-3.0-only
// Real host, client, control socket and media sockets. Use inert displays,
// encoders and decoders to exercise changes and faults without any access
// to the logged-in desktop or persistent pairing data.
#include "client.hpp"
#include "host.hpp"
#include "live_profile.hpp"
#include <QGuiApplication>
#include <QDeadlineTimer>
#include <QPointer>
#include <QSemaphore>
#include <QThread>
#include <cstdio>
#include <map>
#include <set>
#include <atomic>
#include <utility>

using namespace wd;
#define CHECK(v) do { if(!(v)){std::fprintf(stderr,"live check failed at %d: %s\n",__LINE__,#v);return 1;} }while(false)

namespace {
std::string registrationFailure;
std::atomic_int nextDisplay{0},liveCaptures{0},createdCaptures{0},audioCaptures{0};
int renderers=0,opened=0,packets=0,displayChanges=0;
bool failNextRenderer=false,failRebind=false,failEarlyRenderer=false;
int rebound=0;
QPointer<render::Video> lastOpened;
std::function<void()> nextRenderer;
bool hardwareAvailable=true, screenAccess=true;
int placementOffset=0;
int encoderProbes=0;
std::atomic_bool checkStopDispatch{false},blockedDuringStop{false};
std::atomic_bool sampleAudio{false};
std::atomic<Host*> disconnectDuringStop{nullptr};
std::atomic_int failCaptureId{0};
std::atomic_int keyRequests{0};
std::atomic_uint lastKeyDisplay{0};
bool until(auto ready,int budget=4000){
    QDeadlineTimer deadline(budget);
    while(!ready() && !deadline.hasExpired()){
        QCoreApplication::processEvents(QEventLoop::AllEvents,10);
        QThread::msleep(1);
    }
    return ready();
}
QVariantMap row(QString role,int x,int w=1920,int h=1080,int hz=120){
    return {{"role",role},{"enabled",true},{"source","mac"},{"x",x},{"y",0},
            {"width",w},{"height",h},{"fps",hz},{"bitrate",60000000},{"macInput",true},
            {"rotation",0},{"screen",role},{"yuv444",true},{"hidpi",false}};
}
}
namespace wd {
struct DisplayManager::State { std::map<std::string,unsigned> ids; };
DisplayManager::DisplayManager()=default;
DisplayManager::~DisplayManager()=default;
std::pair<int,int> builtInSize(){return {1512,982};}
std::vector<ActiveDisplay> existingDisplays(){return {};}
ActiveDisplay existingDockCenter(){return {};}
bool DisplayManager::needsUpdate() const{return false;}
bool DisplayManager::reflowLaptop(std::vector<ActiveDisplay>&){return false;}
bool DisplayManager::observe(std::vector<ActiveDisplay>&){return false;}
void DisplayManager::stop(){state_.reset();}
std::vector<ActiveDisplay> DisplayManager::start(const std::vector<DisplaySpec>& specs,DisplayBackend,DisplayIssues* issues){
    state_=std::make_unique<State>();
    return update(specs,issues);
}
std::vector<ActiveDisplay> DisplayManager::update(const std::vector<DisplaySpec>& specs,DisplayIssues* issues){
    ++displayChanges;
    std::vector<ActiveDisplay> out;
    State next;
    for(auto& d:specs){
        if(d.role==registrationFailure && issues){
            issues->emplace(d.role,"Unavailable in test");
            continue;
        }
        auto id=state_->ids[d.role];
        if(!id) id=unsigned(++nextDisplay);
        next.ids[d.role]=id;
        out.push_back({d,id});
        out.back().spec.x+=placementOffset;
    }
    *state_=next;
    if(out.empty()) stop();
    return out;
}
}
namespace wd::capture {
struct Stream::Impl {
    Config cfg;
    Callbacks cb;
    bool started=false;
    void sample(){
        auto frame=QByteArray::number(cfg.display_id);
        cb.video(reinterpret_cast<const uint8_t*>(frame.data()),frame.size(),nowUs(),true);
        if(cfg.audio && sampleAudio.exchange(false)){
            const int16_t pcm[4]{};
            cb.audio(pcm,2,nowUs());
        }
    }
};
Stream::Stream():impl_(std::make_unique<Impl>()){}
Stream::~Stream(){stop();}
bool screen_access(){return screenAccess;}
bool hardware_available(Codec,uint32_t,uint32_t){++encoderProbes;return hardwareAvailable;}
bool Stream::start(const Config& cfg,Callbacks cb,std::string& error){
    if(int(cfg.display_id)==failCaptureId){error="Synthetic capture failure";return false;}
    impl_->cfg=cfg;impl_->cb=std::move(cb);
    impl_->started=true;
    ++liveCaptures;++createdCaptures;
    if(cfg.audio) ++audioCaptures;
    impl_->sample();
    return true;
}
void Stream::stop(){
    if(!impl_->started) return;
    if(auto* host=disconnectDuringStop.exchange(nullptr))
        QMetaObject::invokeMethod(host,&Host::undock,Qt::QueuedConnection);
    if(checkStopDispatch.exchange(false)){
        auto ready=std::make_shared<QSemaphore>();
        QMetaObject::invokeMethod(QCoreApplication::instance(),[ready]{ready->release();},Qt::QueuedConnection);
        if(!ready->tryAcquire(1,1000)) blockedDuringStop=true;
    }
    if(impl_->cfg.audio) --audioCaptures;
    impl_->started=false;--liveCaptures;
}
bool Stream::set_audio(bool value){
    if(impl_->cfg.audio!=value) audioCaptures+=value?1:-1;
    impl_->cfg.audio=value;return true;
}
bool Stream::set_bitrate(uint32_t value){impl_->cfg.bitrate_bps=value;impl_->sample();return true;}
bool Stream::show_cursor(bool){return true;}
void Stream::request_idr(){
    ++keyRequests;
    lastKeyDisplay=impl_->cfg.display_id;
    impl_->sample();
}
Stats Stream::stats() const{return {};}
}
namespace wd::render {
struct Video::State{Stats counts;bool detached=false;};
Video::Video(QObject* p):QObject(p){}
Video::~Video(){stop();}
bool Video::start(VideoConfig,QScreen*,QString& error,Video*){
    if(auto callback=std::exchange(nextRenderer,{})) callback();
    if(std::exchange(failNextRenderer,false)){error="Synthetic renderer failure";return false;}
    lastOpened=this;
    ++opened;++renderers;d=std::make_shared<State>();
    // The queued error reaches the client after setup but before WD_PLAY.
    if(std::exchange(failEarlyRenderer,false)) emit this->error("Synthetic early decode failure");
    return true;
}
void Video::stop(){if(d){--renderers;d.reset();}}
void Video::detachOutput(){if(d) d->detached=true;}
bool Video::rebindOutput(QScreen* screen){
    if(!d || !screen || !d->detached || std::exchange(failRebind,false)) return false;
    d->detached=false;
    ++rebound;
    return true;
}
void Video::submit(QByteArray buf,qint64,bool){
    if(!d) return;
    ++packets;++d->counts.received;++d->counts.decoded;
    d->counts.sampleHash=buf;
}
QWindow* Video::window() const{return nullptr;}
void Video::showStream(bool){}
Stats Video::stats() const{return d?d->counts:Stats{};}
Stats Video::takeStats(Peaks&) {return stats();}
}

int main(int argc,char** argv){
    qputenv("QT_QPA_PLATFORM","offscreen");
    QGuiApplication app(argc,argv);
    CHECK(QSslSocket::setActiveBackend("openssl"));
    // Both endpoints can emit signals during shutdown. The observed state
    // must outlive them even on an early assertion failure.
    QString pin;
    bool pending=false;
    int online=0,offline=0,updates=0,inputReleases=0,workspaceChanges=0,negotiated=0;
    QString problem;
    Host host(true);
    CHECK(host.listen(QHostAddress::LocalHost));
    Client pc(true,true);
    QObject::connect(&pc,&Client::deskReleased,[&]{++inputReleases;});
    QObject::connect(&host,&Host::workspaceChanged,[&]{++workspaceChanges;});
    QObject::connect(&host,&Host::readyForTest,[&]{++negotiated;});
    QObject::connect(&pc,&Client::pin,[&](QString code){pin=code;if(pending&&!pin.isEmpty()) host.submitPin(pin);});
    QObject::connect(&host,&Host::pinRequested,[&](QString){pending=true;if(!pin.isEmpty())host.submitPin(pin);});
    QObject::connect(&pc,&Client::online,[&]{++online;});
    QObject::connect(&pc,&Client::applied,[&](QString message){problem=message;++updates;});
    QObject::connect(&pc,&Client::offline,[&](QString s,bool){++offline;qWarning()<<s;});
    QObject::connect(&host,&Host::status,[](QString s){qInfo()<<s;});
    auto left=row("left",-1920), center=row("center",0), right=row("right",1920);
    auto tv=row("display4",3840,3840,2160,60);
    tv["source"]="windows";
    QVariantMap options{{"host","127.0.0.1"},{"port",int(host.port())},{"codec",2},
       {"audio",true},{"viewOnly",true},{"grace",5},{"volume",1.0}};
    auto desk=[&]{return QVariantList{left,center,right,tv};};
    options["monitors"]=desk();
    pc.start(options,true);
    CHECK(until([&]{return pc.running() && packets>=3;}));
    CHECK(pc.supportsUpdates() && online==1 && offline==0 && renderers==3 && liveCaptures==3 && audioCaptures==1);
    const auto initial=host.activeScreens();
    const int initialWorkspaceChanges=workspaceChanges;
    CHECK(initial.size()==3);
    if (app.arguments().contains("--heartbeat-gap")) {
        struct Gap : QObject {
            int missed=0;
            bool eventFilter(QObject* object,QEvent* event) override {
                if (event->type()!=QEvent::Timer) return false;
                auto* timer=qobject_cast<QTimer*>(object);
                if (!timer || timer->interval()!=500 || timer->timerType()!=Qt::PreciseTimer) return false;
                ++missed;
                return true;
            }
        } gap;
        int pings=0;
        for(auto* link:host.findChildren<Link*>())
            QObject::connect(link,&Link::received,&gap,[&](Frame h,QByteArray) {
                if (h.type==WD_PING) ++pings;
            });
        CHECK(until([&]{return pings>0;}));
        const auto initialPings=pings;
        app.installEventFilter(&gap);
        until([&]{return offline!=0;},4800);
        app.removeEventFilter(&gap);
        qInfo()<<"Missed heartbeats"<<gap.missed<<"offline"<<offline;
        CHECK(gap.missed>=9 && pings==initialPings && offline==0);
        CHECK(until([&]{return pings>=initialPings+2;},1800));
        CHECK(online==1 && !offline && renderers==3 && opened==3 && createdCaptures==3);
        const auto after=host.activeScreens();
        CHECK(after.size()==initial.size());
        for (size_t i=0;i<after.size();++i) CHECK(initial[i].id==after[i].id);
        app.installEventFilter(&gap);
        CHECK(until([&]{return offline==1;},9500));
        app.removeEventFilter(&gap);
        CHECK(!pc.running() && inputReleases>0);
        return 0;
    }
    auto apply=[&](QVariantList rows){
        const auto count=updates;
        options["monitors"]=rows;
        pc.updateSession(options);
        return until([&]{return updates==count+1 || offline;}) && problem.isEmpty() && !offline &&
               pc.running() && !pc.applying() && online==1;
    };
    const auto initialKey=live::topology(options);
    options["outputId"]="test";options["volume"]=0.2;options["dark"]=true;
    CHECK(initialKey==live::topology(options));
    pc.configure(options);
    CHECK(opened==3 && createdCaptures==3);
    options["audio"]=false;
    CHECK(apply(desk()));
    CHECK(audioCaptures==0 && renderers==3 && opened==3 && createdCaptures==3);
    options["audio"]=true;
    CHECK(apply(desk()));
    CHECK(audioCaptures==1 && createdCaptures==3);
    CHECK(displayChanges==1);
    CHECK(inputReleases==0 && workspaceChanges==initialWorkspaceChanges);
    auto rollback=options;
    auto alteredLeft=left;
    alteredLeft["fps"]=75;
    rollback["monitors"]=QVariantList{alteredLeft,center,right,tv};
    screenAccess=false;
    pc.updateSession(rollback);
    CHECK(until([&]{return !pc.applying();}));
    CHECK(pc.running() && problem.contains("Screen Recording") && inputReleases==0 && opened==3);
    screenAccess=true;
    tv["macInput"]=false;
    CHECK(apply(desk()));
    CHECK(inputReleases==1 && workspaceChanges>initialWorkspaceChanges);
    tv["macInput"]=true;
    CHECK(apply(desk()));
    CHECK(displayChanges==1 && opened==3 && createdCaptures==3);
    tv["source"]="mac";
    registrationFailure="display4";
    CHECK(apply(desk()));
    CHECK(pc.summary().contains("display4 unavailable") && opened==3 && createdCaptures==3);
    registrationFailure.clear();
    CHECK(apply(desk()));
    CHECK(until([&]{return packets>=4;}));
    CHECK(renderers==4 && opened==4 && liveCaptures==4 && createdCaptures==4);
    for(int fps : {144,120,60}){
        tv["fps"]=fps;
        const int before=opened,frames=packets;
        const int beforeRelease=inputReleases,beforeWorkspace=workspaceChanges;
        checkStopDispatch=true;
        CHECK(apply(desk()));
        CHECK(until([&]{return packets>frames;}));
        CHECK(!checkStopDispatch && !blockedDuringStop);
        CHECK(inputReleases==beforeRelease && workspaceChanges==beforeWorkspace);
        CHECK(opened==before+1 && createdCaptures==opened && renderers==4 && liveCaptures==4);
        for(int i=0;i<3;++i) CHECK(initial[i].id==host.activeScreens().at(i).id);
    }
    const int count=opened;
    const int beforeMove=inputReleases;
    tv["y"]=-540;
    CHECK(apply(desk()));
    CHECK(inputReleases==beforeMove+1);
    CHECK(opened==count && createdCaptures==count);
    tv["macInput"]=false;tv["source"]="windows";
    CHECK(apply(desk()));
    CHECK(renderers==3 && opened==count && liveCaptures==3);
    // Drop a lower index, then deliver data on the old higher-index socket.
    CHECK(apply({center,right,tv}));
    CHECK(renderers==2 && opened==count && liveCaptures==2);
    const auto before=packets;
    const auto keyBeforeRate=live::topology(options);
    right["bitrate"]=75000000;
    options["monitors"]=QVariantList{center,right,tv};
    CHECK(live::topology(options)==keyBeforeRate);
    pc.configure(options);
    CHECK(until([&]{return packets>before;}));
    CHECK(pc.summary().contains("right received=2"));
    CHECK(apply(desk()));
    CHECK(renderers==3 && opened==count+1);
    failCaptureId=int(host.activeScreens().at(2).id);
    right["yuv444"]=false;
    CHECK(apply(desk()));
    CHECK(until([&]{return pc.summary().contains("Synthetic capture failure");}));
    CHECK(liveCaptures==2 && pc.running() && !offline);
    failCaptureId=0;
    CHECK(apply(desk()));
    CHECK(liveCaptures==3 && renderers==3 && online==1);
    const auto priorCenter=center;
    const auto runningCaptures=createdCaptures.load();
    failCaptureId=int(host.activeScreens().at(1).id);
    center["yuv444"]=!center["yuv444"].toBool();
    CHECK(apply(desk()));
    CHECK(until([&]{return pc.summary().contains("center unavailable: Synthetic capture failure");}));
    CHECK(until([&]{return audioCaptures==1;},500));
    CHECK(createdCaptures==runningCaptures && liveCaptures==2 && !offline);
    failCaptureId=0;
    center=priorCenter;
    CHECK(apply(desk()));
    CHECK(until([&]{return audioCaptures==1 && liveCaptures==3;}));
    CHECK(createdCaptures==runningCaptures+1 && online==1);
    // PC failed to open only the newly added output. It still binds the
    // negotiated link, then retires it without touching the old streams.
    tv["source"]="mac";
    failNextRenderer=true;
    const auto priorOpens=opened;
    CHECK(apply(desk()));
    CHECK(until([&]{return liveCaptures==3 && pc.summary().contains("Synthetic renderer failure");}));
    CHECK(opened==priorOpens && renderers==3 && offline==0);
    CHECK(apply(desk()));
    CHECK(liveCaptures==4 && renderers==4 && opened==priorOpens+1);
    tv["source"]="windows";
    CHECK(apply(desk()));
    const auto confirmed=updates;
    auto invalid=options;
    invalid["monitors"]=QVariantList{center,center};
    pc.updateSession(invalid);
    CHECK(updates==confirmed+1 && !problem.isEmpty() && !pc.applying() && pc.running());
    CHECK(liveCaptures==3 && renderers==3 && online==1 && offline==0);
    left["source"]=center["source"]=right["source"]="windows";
    CHECK(apply(desk()));
    CHECK(liveCaptures==0 && renderers==0 && host.activeScreens().empty());
    center["source"]="mac";
    CHECK(apply(desk()));
    CHECK(liveCaptures==1 && renderers==1 && audioCaptures==1);
    // Removing a physical LG promotes the native TV from display4 to right.
    // The remaining media channels must still belong to their original LGs.
    left["source"]=right["source"]="mac";
    tv["macInput"]=true;
    CHECK(apply(desk()));
    const auto full=host.activeScreens();
    CHECK(full.size()==3);
    auto adjacent=tv;
    adjacent["role"]="right";
    adjacent["x"]=1920;
    for(int pass=0;pass<2;++pass){
        const auto opensBefore=opened;
        CHECK(apply({left,center,adjacent}));
        CHECK(liveCaptures==2 && renderers==2 && opened==opensBefore);
        CHECK(pc.summary().contains("right native"));
        CHECK(apply(desk()));
        CHECK(liveCaptures==3 && renderers==3 && opened==opensBefore+1);
        CHECK(pc.summary().contains("display4 native"));
        CHECK(full[0].id==host.activeScreens().at(0).id && full[1].id==host.activeScreens().at(1).id);
    }
    {
        // Identify the left media link by a frame. Drop it after the host
        // selects reuse but before the client sees the new WD_READY.
        QPointer<Link> channel;
        QObject witness;
        for(auto* link:pc.findChildren<Link*>())
            QObject::connect(link,&Link::received,&witness,[&,link](Frame h,QByteArray){
                if(h.type==WD_VIDEO && h.track==0) channel=link;
            });
        left["bitrate"]=65000000;
        options["monitors"]=desk();
        pc.configure(options);
        CHECK(until([&]{return bool(channel);}));
        QObject::connect(&host,&Host::readyForTest,&witness,[&]{
            if(channel) channel->end("Synthetic media loss");
        },Qt::SingleShotConnection);
        right["fps"]=75;
        CHECK(apply(desk()));
        CHECK(until([&]{return liveCaptures==2;}));
        CHECK(pc.summary().contains("left unavailable: Synthetic media loss") && renderers==2);
        right["bitrate"]=70000000;
        options["monitors"]=desk();
        pc.configure(options);
        CHECK(until([&]{return pc.summary().contains("right received=2 ");}));
        const auto before=createdCaptures.load();
        CHECK(apply(desk()));
        CHECK(createdCaptures==before+1 && renderers==3);
        CHECK(until([&]{return pc.summary().contains("left received=1 ");}));
    }
    CHECK(!offline && online==1);
    pc.stop();
    CHECK(until([&]{return !host.active() && !liveCaptures;}));
    CHECK(!renderers);

    // A renderer can fail while other captures are still starting. Complete
    // the bind and report only that role, then retry on the existing session.
    failEarlyRenderer=true;
    pc.start(options,true);
    CHECK(until([&]{return offline || (pc.running() && liveCaptures==2);}));
    CHECK(!offline && pc.summary().contains("left unavailable: Synthetic early decode failure"));
    CHECK(until([&]{return pc.summary().contains("center received=1 ") && pc.summary().contains("right received=1 ");}));
    const auto priorStarts=createdCaptures.load();
    pc.updateSession(options);
    CHECK(until([&]{return !pc.applying() && liveCaptures==3;}));
    CHECK(!offline && pc.running() && createdCaptures==priorStarts+1);
    CHECK(until([&]{return pc.summary().contains("left received=1 ");}));
    pc.stop();
    CHECK(until([&]{return !host.active() && !liveCaptures;}));

    left["yuv444"]=center["yuv444"]=right["yuv444"]=false;
    options["codec"]=0;
    options["monitors"]=desk();
    pc.start(options,true);
    CHECK(until([&]{return pc.running() && audioCaptures==1;}));
    CHECK(encoderProbes>0 && liveCaptures==3 && renderers==3);
    const int probes=encoderProbes, starts=opened, captures=createdCaptures, releases=inputReleases, workspaces=workspaceChanges;
    hardwareAvailable=false;
    center["bitrate"]=65000000;
    left["fps"]=144;
    options["monitors"]=desk();
    sampleAudio=true;
    pc.updateSession(options);
    CHECK(until([&]{return !pc.applying() && !sampleAudio;}));
    CHECK(pc.running() && problem.isEmpty() && !offline);
    CHECK(encoderProbes==probes && opened==starts+1 && createdCaptures==captures+1);
    CHECK(inputReleases==releases && workspaceChanges==workspaces);
    CHECK(pc.summary().contains("audioFrames=2"));
    const auto mapped=live::inputMap(live::topology(options));
    for(const auto& field:{"screen","rotation","macInput","source","suspend"}){
        auto candidate=options;
        auto changed=tv;
        if(QString(field)=="screen") changed["screen"]="different";
        else if(QString(field)=="rotation") changed["rotation"]=180;
        else if(QString(field)=="source") changed["source"]="mac";
        else changed[field]=!changed[field].toBool();
        candidate["monitors"]=QVariantList{left,center,right,changed};
        CHECK(live::inputMap(live::topology(candidate))!=mapped);
    }
    placementOffset=32;
    left["hidpi"]=true;
    options["monitors"]=desk();
    CHECK(live::inputMap(live::topology(options))==mapped);
    pc.updateSession(options);
    CHECK(until([&]{return !pc.applying();}));
    CHECK(pc.running() && !offline && opened==starts+2);
    CHECK(inputReleases==releases+1 && workspaceChanges>workspaces);
    {
        const int before=opened,frames=packets,retained=inputReleases,requests=keyRequests;
        const auto target=host.activeScreens().front().id;
        auto* screen=pc.outputScreen(0);
        CHECK(screen && QMetaObject::invokeMethod(&pc,"outputRemoved",Qt::DirectConnection,Q_ARG(QScreen*,screen)));
        CHECK(!pc.outputScreen(0) && pc.summary().contains("left unavailable"));
        pc.updateSession(options);
        CHECK(until([&]{return !pc.applying() && packets>frames;}));
        CHECK(pc.running() && !offline && pc.outputScreen(0)==screen);
        CHECK(opened==before && rebound==1 && retained==inputReleases);
        CHECK(keyRequests==requests+1 && lastKeyDisplay==target);
        failRebind=true;
        const int recoveredFrames=packets;
        CHECK(QMetaObject::invokeMethod(&pc,"outputRemoved",Qt::DirectConnection,Q_ARG(QScreen*,screen)));
        pc.updateSession(options);
        CHECK(until([&]{return !pc.applying() && packets>recoveredFrames;},1200));
        CHECK(!failRebind && pc.running() && !offline && opened==before+1 && rebound==1);
        CHECK(keyRequests==requests+2 && lastKeyDisplay==target);
        CHECK(lastOpened);
        lastOpened->requestIdr();
        lastOpened->requestIdr();
        left["fps"]=120;
        options["monitors"]=desk();
        pc.updateSession(options);
        CHECK(until([&]{return !pc.applying();}));
        const int settledRequests=keyRequests;
        CHECK(!until([&]{return keyRequests!=settledRequests;},170));
    }
    {
        int earlyPings=0,resumed=0;
        bool hostPlaying=false;
        QObject witness;
        QObject::connect(&host,&Host::status,&witness,[&](QString text){
            if(text.contains("HEVC")) hostPlaying=true;
        });
        for(auto* link:host.findChildren<Link*>()){
            QObject::connect(link,&Link::received,&witness,[&](Frame h,QByteArray){
                if(h.type!=WD_PING || !hostPlaying) return;
                if(pc.applying()) ++earlyPings;
                else ++resumed;
            });
        }
        // A local output rebind needs a new renderer but no new video connection.
        // A nested event loop can dispatch the old heartbeat before WD_PLAY is read.
        nextRenderer=[&]{
            until([&]{return earlyPings>0;},800);
            if(app.arguments().contains("--slow-rebind")) QThread::msleep(4100);
        };
        left["rotation"]=180;
        options["monitors"]=desk();
        const int capturesBefore=createdCaptures, openedBefore=opened;
        pc.updateSession(options);
        CHECK(until([&]{return resumed || offline;},8000));
        qInfo()<<"Local rebind: premature pings"<<earlyPings<<"resumed"<<resumed<<"disconnects"<<offline;
        CHECK(hostPlaying && !nextRenderer && !earlyPings && resumed && !offline);
        CHECK(pc.running() && !pc.applying() && opened==openedBefore+1 && createdCaptures==capturesBefore);
    }
    const int settled=negotiated;
    disconnectDuringStop=&host;
    left["fps"]=90;
    options["monitors"]=desk();
    pc.updateSession(options);
    CHECK(until([&]{return !pc.running() && offline==1;}));
    CHECK(until([&]{return !host.active() && !liveCaptures;}));
    CHECK(!disconnectDuringStop && negotiated==settled && !renderers && !audioCaptures);
    return 0;
}
