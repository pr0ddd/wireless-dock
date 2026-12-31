// SPDX-License-Identifier: GPL-3.0-only
#include "wd_ui.hpp"
#include "brightness_edit.hpp"
#include "remote_profile.hpp"
#include "monitor_profile.hpp"
#include "../bitrates.hpp"
#include "../../shared/input/desk_controls.hpp"
#include "../../shared/windows_display.hpp"

#include <QApplication>
#include <QAudioDevice>
#include <QHash>
#include <QJsonDocument>
#include <QKeySequence>
#include <QMediaDevices>
#include <QMenu>
#include <QPainter>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickItem>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QSystemTrayIcon>
#include <algorithm>
#include <array>
#include <stdexcept>

static void initDockResources() {
    Q_INIT_RESOURCE(wd_ui);
}

namespace wd::ui {
namespace {
using namespace monitor;
constexpr int MaxProfiles = 32;
struct Preset {
    int side, center;
    int codec; // 0 keeps the user's current selection
    int rate(const QVariantMap& row) const { return row["role"] == "center" ? center : side; }
};
constexpr std::array<Preset, 5> presets{{
    {45, 60, 0}, {60, 120, 0}, {90, 90, 0}, {120, 120, 0}, {144, 240, 2}
}};

QIcon logo() {
    QIcon result;
    for (int side : {16, 24, 32, 48, 64, 128}) {
        QPixmap pix(side, side);
        pix.fill(Qt::transparent);
        QPainter p(&pix);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(side / 32., side / 32.);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#152f3b"));
        p.drawRoundedRect(QRectF(0, 0, 32, 32), 8, 8);
        p.setBrush(QColor("#74ddfc"));
        p.drawRoundedRect(QRectF(4, 10, 5, 12), 1.3, 1.3);
        p.drawRoundedRect(QRectF(11, 10, 10, 12), 1.3, 1.3);
        p.drawRoundedRect(QRectF(23, 7, 5, 18), 1.3, 1.3);
        p.end();
        result.addPixmap(pix);
    }
    return result;
}

QVariantMap defaults() {
    return {
        {"host", QString()}, {"port", 49829}, {"autoConnect", false},
        {"viewOnly", false}, {"relative", false}, {"localCursor", false},
        {"audio", true}, {"volume", 1.0}, {"outputId", QString()},
        {"grace", 15}, {"codec", 0}, {"remap", QVariantMap()},
        {"hotkeys", QStringList{"Ctrl+Alt+F12", "Ctrl+Alt+F11", "Ctrl+Alt+F10", "Ctrl+Alt+F9"}},
        {"macbook", QVariantMap{{"x", 204}, {"y", 1080}, {"width", 1512}, {"height", 982}, {"enabled", true}}},
        {"monitors", QVariantList{}}
    };
}

bool validProfile(const QVariantMap& config) {
    return config["hotkeys"].toStringList().size() == 4 && validRows(config["monitors"].toList());
}

QVariantList screenInfo() {
    auto screens = QGuiApplication::screens();
    std::stable_sort(screens.begin(), screens.end(), [](const QScreen* a, const QScreen* b) {
        if (a->geometry().x() != b->geometry().x()) return a->geometry().x() < b->geometry().x();
        if (a->geometry().y() != b->geometry().y()) return a->geometry().y() < b->geometry().y();
        return a->name() < b->name();
    });
    QVariantList list;
    for (QScreen* s : screens) {
        const auto size = s->size() * s->devicePixelRatio();
        if (size.isEmpty()) continue;
        const int orientation = size.width() < size.height() ? 90 : 0;
        const auto refresh = display::desktopRefresh(s);
        const QString label = QString("%1%2×%3  ·  %4 Hz  ·  %5%")
                .arg(s->name().isEmpty() ? QString() : s->name() + "  ·  ").arg(size.width()).arg(size.height()).arg(qRound(refresh))
                .arg(qRound(s->devicePixelRatio() * 100));
        list.append(QVariantMap{{"name", s->name()}, {"label", label}, {"serial", s->serialNumber()},
                                {"primary", s == QGuiApplication::primaryScreen()},
                                {"width", size.width()}, {"height", size.height()}, {"orientation", orientation},
                                {"refresh", refresh}, {"dpr", s->devicePixelRatio()}});
    }
    return list;
}

} // namespace

struct Panel::Impl {
    struct Local {
        QSettings store{QSettings::IniFormat, QSettings::UserScope, "WirelessDock", "DockPanel"};
        QMediaDevices devices;
        QMenu menu;
        QSystemTrayIcon tray;
        QString peer;
        QAction* summary = nullptr;
        QAction* stop = nullptr;
    };
    // These objects are never constructed by the Mac's remote editor.
    std::unique_ptr<Local> local;
    QVariantList remoteOutputs;
    QVariantMap liveFormats;
    QVariantMap issues;
    bool background = false;
    bool available = false;
    bool loaded = false;
    bool canQueue = false;
    QVariantMap applied;
    QSize macSize{1512, 982};
    bool macVisible = true;
    QVariantMap profiles, workspaces;
    QVariantMap controls;
    QString profile;
    QVariantMap appearance;
    QVariantMap current;
    QVariantList screens;
    QVariantList observedScreens;
    QSet<int> missingScreens;
    QString status, pin, stats;
    struct Readback { QString screen; int percent; };
    QHash<QString, Readback> brightness;
    QHash<QString, BrightnessEdit*> edits;
    bool connected = false, busy = false, desktopLocked = false;
    QQuickWindow* window = nullptr;
    std::unique_ptr<QQmlApplicationEngine> engine;
};

Panel::Panel(QObject* parent, bool remoteEditor, bool background) : QObject(parent), d(std::make_unique<Impl>()) {
    d->background = background && !remoteEditor;
    QVariantMap stored;
    if (!remoteEditor) {
        d->local = std::make_unique<Impl::Local>();
        d->observedScreens = d->screens = screenInfo();
        stored = QJsonDocument::fromJson(d->local->store.value("v1").toByteArray()).toVariant().toMap();
    }
    if(remoteEditor){
        QSettings prefs(QSettings::IniFormat,QSettings::UserScope,"WirelessDock","Workspaces");
        d->workspaces=QJsonDocument::fromJson(prefs.value("profiles").toByteArray()).toVariant().toMap();
        for(const auto& item:desk::controls)
            d->controls.insert(item.name,item.read(prefs.value(item.name)));
        if(!prefs.contains(desk::sideEdges.name))
            d->controls[desk::sideEdges.name]=int(QSettings().value(desk::sideEdges.name,true).toBool());
    }else{
        for(const auto& item:desk::controls) d->controls.insert(item.name,item.initial);
    }
    d->appearance = {{"language", "en"},
                     {"dark", stored.value("dark", true).toBool()},
                     {"motion", stored.value("motion", true).toBool()}};
    const auto saved = stored["profiles"].toMap();
    for (auto it = saved.begin(); it != saved.end(); ++it) {
        if (it.key().isEmpty() || !validProfile(it.value().toMap())) continue;
        auto map = defaults();
        map.insert(it.value().toMap());
        map["hotkeys"] = map["hotkeys"].toStringList();
        auto rows = map["monitors"].toList();
        for (int i = 0; i < rows.size(); ++i) {
            auto m = rows[i].toMap();
            if (!m.contains("rotation")) {
                m["rotation"] = m["role"] == "right" ? 90 : 0;
                if (m["role"] == "right" && m["width"].toInt() == 1920 && m["height"].toInt() == 1080) {
                    m["width"] = 1080;
                    m["height"] = 1920;
                    if (m["y"].toInt() == 0) m["y"] = -416;
                }
            }
            for (auto key : {"screen", "serial"})
                if (!m.contains(key)) m[key] = QString();
            // Profiles with rotation can also predate per-display text options.
            for (auto key : {"yuv444", "hidpi"})
                if (!m.contains(key)) m[key] = false;
            rows[i] = m;
        }
        map["monitors"] = rows;
        adapt(map, d->screens);
        d->profiles[it.key()] = map;
    }
    if (d->profiles.isEmpty()) {
        auto config = defaults();
        adapt(config, d->screens);
        d->profiles["Home"] = config;
    }
    d->profile = stored["active"].toString();
    if (!d->profiles.contains(d->profile)) d->profile = d->profiles.firstKey();
    d->current = d->profiles[d->profile].toMap();
    d->applied = snapshot();
    const auto icon = logo();
    connect(this, &Panel::settingsChanged, this, &Panel::validationChanged);
    connect(this, &Panel::draftChanged, this, &Panel::brightnessChanged);
    connect(this, &Panel::brightnessChanged, this, &Panel::brightnessPreviewChanged);
    if (!remote()) {
        connect(qApp, &QGuiApplication::screenAdded, this, &Panel::watchScreens);
        connect(qApp, &QGuiApplication::screenRemoved, this, &Panel::watchScreens);
        connect(qApp, &QGuiApplication::primaryScreenChanged, this, &Panel::refresh);
        connect(&d->local->devices, &QMediaDevices::audioOutputsChanged, this, &Panel::refresh);
        connect(this, &Panel::validationChanged, this, &Panel::updateTray);
        connect(this, &Panel::stateChanged, this, &Panel::updateTray);
        watchScreens();
        updateTray();
        if (d->background || QSystemTrayIcon::isSystemTrayAvailable()) {
            d->local->tray.setIcon(icon);
            d->local->tray.setContextMenu(&d->local->menu);
            connect(&d->local->tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
                if (d->background) {
                    if (reason == QSystemTrayIcon::Trigger) d->local->menu.popup(QCursor::pos());
                } else if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) show();
            });
            d->local->tray.show();
        }
    }
    if (d->background) return;
    initDockResources();
    d->engine = std::make_unique<QQmlApplicationEngine>();
    d->engine->rootContext()->setContextProperty("dock", this);
    d->engine->load(QUrl("qrc:/wirelessdock/Main.qml"));
    d->window = qobject_cast<QQuickWindow*>(d->engine->rootObjects().value(0));
    if (!d->window) throw std::runtime_error("Unable to load Wireless Dock QML");
    d->window->setIcon(icon);
#ifdef Q_OS_MACOS
    if (remote()) new QShortcut(QKeySequence::Close, d->window, d->window, &QWindow::close);
#endif
}

Panel::~Panel() = default;
bool Panel::remote() const { return !d->local; }
bool Panel::remoteAvailable() const { return !remote() || d->available; }
bool Panel::remoteLoaded() const { return !remote() || d->loaded; }
bool Panel::canQueueConnection() const { return remote() && d->canQueue && !d->available; }
void Panel::setCanQueueConnection(bool enabled) {
    if (!remote() || d->canQueue==enabled) return;
    d->canQueue=enabled;
    Q_EMIT stateChanged();
}
void Panel::setRemoteAvailable(bool available) {
    if (!remote() || available == d->available) return;
    d->available = available;
    if (!available) clearBrightness();
    Q_EMIT stateChanged();
}
bool Panel::editing() const {
    // Includes typed but not-yet-committed numbers, a drag and the volume thumb.
    return dirty() || (d->window && d->window->property("editingPending").toBool());
}

QVariantMap Panel::remoteSnapshot() const {
    if (remote()) return {};
    const auto profile = d->applied["active"].toString();
    const auto raw = d->applied["profiles"].toMap()[profile].toMap();
    return {{"profile", profile}, {"config", media::publicConfig(raw, settings()["macbook"].toMap())},
            {"screens", displays()}, {"outputs", outputs()}, {"brightness", brightness()}};
}
bool Panel::applyRemote(const QVariantMap& config, QString& error) {
    error.clear();
    auto reject = [&](QString message) { error = message; return false; };
    if (remote() || busy()) return reject("PC is busy");
    if (editing()) return reject("Unsaved edits on PC");
    if (!media::validConfig(config)) return reject("Invalid remote settings");
    const auto current = settings();
    const auto mac = config["macbook"].toMap();
    const auto currentMac = current["macbook"].toMap();
    for (auto key : {"width", "height", "enabled"})
        if (mac[key] != currentMac[key]) return reject("Mac display changed");
    // Match manual choices against the actual Windows inventory. An unchanged
    // disabled assignment is allowed to outlive a temporarily absent device.
    auto rows = d->current["monitors"].toList();
    const auto incoming = config["monitors"].toList();
    if (incoming.size() != rows.size()) return reject("Monitor inventory changed on PC");
    for (int i = 0; i < rows.size(); ++i) {
        auto row = rows[i].toMap();
        const int match = roleIndex(incoming, row["role"].toString());
        if (match < 0) return reject("Monitor roles changed on PC");
        const auto requested = incoming.at(match).toMap();
        if (!requested["screen"].toString().isEmpty() &&
            (requested["screen"] != row["screen"] || requested["serial"] != row["serial"])) {
            const int output = findScreen(d->screens, requested["screen"].toString(), requested["serial"].toString());
            if (output < 0 || requested["screen"] != d->screens.at(output).toMap()["name"] ||
                requested["serial"].toString() != uniqueSerial(d->screens, output))
                return reject("Display no longer available on PC");
        }
        row.insert(requested);
        rows[i] = row;
    }
    if (!config["outputId"].toString().isEmpty() && config["outputId"] != current["outputId"]) {
        bool found = false;
        for (const auto& device : outputs())
            if (device.toMap()["id"] == config["outputId"]) found = true;
        if (!found) return reject("Audio output no longer available on PC");
    }
    auto next = d->current;
    next["monitors"] = rows;
    if (mac != currentMac) next["macbook"] = mac;
    for (auto key : {"audio", "outputId", "volume", "codec"}) next[key] = config[key];
    auto candidate = next;
    candidate.insert(d->appearance);
    const auto issue = validate(resolveConfig(candidate));
    if (!issue.isEmpty()) return reject(issue);
    if (next == d->current) return true;
    d->current = next;
    updateDraft();
    if (apply()) return true;
    discard();
    return reject("Could not save settings on PC");
}
bool Panel::loadRemote(const QVariantMap& packet, bool replaceDraft) {
    if (!remote() || (!replaceDraft && editing()) || !media::validSnapshot(packet)) return false;
    const auto config = packet["config"].toMap();
    const auto laptop = config["macbook"].toMap();
    if (replaceDraft && d->window) {
        d->window->setProperty("inputPending", false);
        if (auto* field = d->window->activeFocusItem()) field->setFocus(false);
    }
    d->macSize = QSize(laptop["width"].toInt(), laptop["height"].toInt());
    d->macVisible = laptop["enabled"].toBool();
    d->screens = packet["screens"].toList();
    d->remoteOutputs = packet["outputs"].toList();
    d->profile = packet["profile"].toString();
    d->current = defaults();
    d->current.insert(config);
    d->profiles = {{d->profile, d->current}};
    d->applied = snapshot();
    d->loaded = true;
    for (const auto& role : d->edits.keys()) endBrightnessEdit(role);
    d->brightness.clear();
    const auto levels = packet["brightness"].toMap();
    for (const auto& v : settings()["monitors"].toList()) {
        const auto m = v.toMap();
        const auto role = m["role"].toString();
        if (levels.contains(role) && m["enabled"].toBool() && m["present"].toBool())
            d->brightness.insert(role, {m["screen"].toString(), levels[role].toInt()});
    }
    Q_EMIT devicesChanged();
    Q_EMIT draftChanged();
    Q_EMIT validationChanged();
    Q_EMIT stateChanged();
    return true;
}

QWindow* Panel::settingsWindow() const { return d->window; }
void Panel::show() {
    if (!d->window) return;
    if (remote()) d->window->setProperty("page", 0);
    refreshDisplaysIfChanged();
    if (d->window->visibility() == QWindow::Minimized) d->window->showNormal();
    else d->window->show();
    d->window->raise();
    d->window->requestActivate();
}
void Panel::showStats() {
    if (!d->window) return;
    if (d->window->isVisible() && d->window->isActive() && d->window->property("page").toInt() == 3) {
        d->window->hide();
        return;
    }
    show();
    d->window->setProperty("page", 3);
}
void Panel::setStatus(QString value) { d->status = value; Q_EMIT stateChanged(); }
void Panel::setStats(QString value) { d->stats = value; Q_EMIT statsChanged(); }
QVariantMap Panel::liveFormats() const { return d->liveFormats; }
QVariantMap Panel::issues() const {
    auto issues = d->issues;
    if (!d->missingScreens.isEmpty()) {
        for (const auto& value : settings()["monitors"].toList()) {
            const auto row = value.toMap();
            const auto role = row["role"].toString();
            if (row["enabled"].toBool() && !row["present"].toBool() && !issues.contains(role))
                issues.insert(role, role + " · Display disconnected");
        }
    }
    return issues;
}
void Panel::setIssues(QVariantMap issues) {
    if (issues == d->issues) return;
    d->issues = std::move(issues);
    Q_EMIT stateChanged();
}
void Panel::retryOutputs() {
    if (connected() && !busy() && !editing() && !issues().isEmpty()) Q_EMIT retryRequested();
}
void Panel::setLiveFormats(QVariantMap formats) {
    if (d->liveFormats == formats) return;
    d->liveFormats = std::move(formats);
    Q_EMIT liveFormatsChanged();
}
void Panel::setPin(QString value) {
    if (remote() || d->background) return;
    d->pin = value;
    Q_EMIT stateChanged();
    if (!value.isEmpty()) show();
}
bool Panel::desktopLocked() const { return d->desktopLocked; }
void Panel::setDesktopLocked(bool value) {
    if (value == d->desktopLocked) return;
    d->desktopLocked = value;
    Q_EMIT stateChanged();
}
void Panel::setConnected(bool value) {
    d->connected = value;
    if (value) {
        d->pin.clear();
        if (!remote()) { d->busy = false; if (d->window) d->window->hide(); }
    }
    else {
        d->issues.clear();
        clearBrightness();
        if (!remote() && d->observedScreens != d->screens) refresh();
    }
    Q_EMIT stateChanged();
}
void Panel::setBusy(bool value) {
    if (value) for (const auto& role : d->edits.keys()) endBrightnessEdit(role);
    d->busy = value;
    if (!value) d->pin.clear();
    Q_EMIT stateChanged();
}

void Panel::setBrightness(QString role, int percent) {
    if (!connected() || !remoteAvailable()) return;
    if (percent < 0 || percent > 100) {
        endBrightnessEdit(role);
        if (d->brightness.remove(role)) Q_EMIT brightnessChanged();
        return;
    }
    for (const auto& entry : settings()["monitors"].toList()) {
        const auto m = entry.toMap();
        if (m["role"] != role || !m["present"].toBool() || !m["enabled"].toBool()) continue;
        const auto screen = m["screen"].toString();
        auto edit = d->edits.value(role);
        if (edit && (edit->screen != screen || edit->confirmed(percent))) endBrightnessEdit(role);
        const auto old = d->brightness.constFind(role);
        if (old != d->brightness.cend() && old->screen == screen && old->percent == percent) return;
        d->brightness.insert(role, {screen, percent});
        Q_EMIT brightnessChanged();
        return;
    }
}
void Panel::clearBrightness() {
    if (d->brightness.isEmpty()) return;
    for (const auto& role : d->edits.keys()) endBrightnessEdit(role);
    d->brightness.clear();
    Q_EMIT brightnessChanged();
}
QVariantMap Panel::brightness() const {
    QVariantMap result;
    if (!connected() || d->brightness.isEmpty()) return result;
    // Do not direct a live hardware command at a newly assigned draft display.
    for (const auto& entry : draft()["monitors"].toList()) {
        const auto m = entry.toMap();
        const auto role = m["role"].toString();
        const auto reading = d->brightness.constFind(role);
        if (reading != d->brightness.cend() && m["present"].toBool() && m["enabled"].toBool()
            && m["screen"].toString() == reading->screen) result[role] = reading->percent;
    }
    return result;
}
QVariantMap Panel::brightnessPreview() const {
    auto result = brightness();
    for (auto it = d->edits.cbegin(); it != d->edits.cend(); ++it)
        if (result.contains(it.key()) && d->brightness.value(it.key()).screen == it.value()->screen)
            result[it.key()] = it.value()->target;
    return result;
}

void Panel::endBrightnessEdit(const QString& role) {
    if (auto* edit = d->edits.take(role)) {
        edit->cancel();
        Q_EMIT brightnessPreviewChanged();
    }
}

void Panel::adjustBrightness(QString role, int percent, bool final) {
    if (busy() || !remoteAvailable() || !brightness().contains(role) || percent < 0 || percent > 100)
        return endBrightnessEdit(role);
    const auto reading = d->brightness.value(role);
    auto* edit = d->edits.value(role);
    if (edit && edit->screen != reading.screen) return endBrightnessEdit(role);
    if (!edit) {
        if (reading.percent == percent) return;
        edit = new BrightnessEdit(this, reading.screen, reading.percent);
        d->edits.insert(role, edit);
        edit->expire = [this, role] { endBrightnessEdit(role); };
        edit->send = [this, role, edit](int level) {
            if (edit != d->edits.value(role) || edit->screen != d->brightness.value(role).screen) return;
            requestBrightness(role, level);
        };
    }
    edit->move(percent, final);
    Q_EMIT brightnessPreviewChanged();
}

void Panel::requestBrightness(QString role, int percent) {
    if (!remoteAvailable() || busy() || percent < 0 || percent > 100) return;
    const auto readings = brightness();
    if (readings.contains(role))
        Q_EMIT brightnessRequested(role, percent);
}

QVariantList Panel::displays() const { return d->screens; }
QVariantList Panel::outputs() const {
    if (remote()) return d->remoteOutputs;
    QVariantList results;
    for (const auto& device : QMediaDevices::audioOutputs())
        results.append(QVariantMap{{"id", QString::fromLatin1(device.id().toBase64())}, {"label", device.description()}});
    return results;
}
static QSettings workspaceStore(){
    return QSettings(QSettings::IniFormat,QSettings::UserScope,"WirelessDock","Workspaces");
}
QVariantMap Panel::controls() const {return d->controls;}
void Panel::setControl(QString key,int value){
    if(!remote() || d->controls.value(key)==value) return;
    for(const auto& item:desk::controls){
        if(key!=item.name || !item.accepts(value)) continue;
        d->controls[key]=value;
        workspaceStore().setValue(key,value);
        emit controlsChanged();
        return;
    }
}
void Panel::controlWindows(QString role){
    if(remote() && connected() && !busy() && !dirty()) emit windowsRequested(role);
}
void Panel::transferClipboard(bool toWindows){
    if(remote() && connected() && !busy() && !dirty() && d->controls["clipboard"].toBool())
        emit clipboardRequested(toWindows);
}
QStringList Panel::workspaces() const {return d->workspaces.keys();}
int Panel::workspaceShortcut(QString name) const {return d->workspaces.value(name).toMap()["key"].toInt();}
QString Panel::workspace() const {
    if(!remoteLoaded() || !remote()) return {};
    const auto config=media::publicConfig(d->current,draft()["macbook"].toMap());
    for(auto i=d->workspaces.cbegin();i!=d->workspaces.cend();++i){
        auto saved=i.value().toMap();
        if(saved["config"].toMap()==config && sameDesk(saved["inventory"].toList(),inventory(d->screens))) return i.key();
    }
    return {};
}
bool Panel::saveWorkspace(QString name,int shortcut){
    name=name.trimmed();
    if(!remote() || !remoteAvailable() || !remoteLoaded() || busy() || !draftValidation().isEmpty() ||
       name.isEmpty() || name.size()>40 || name.contains(QChar::Null) || shortcut<0 || shortcut>9) return false;
    for(const auto& other:workspaces())
        if(other!=name && shortcut && workspaceShortcut(other)==shortcut) return false;
    const auto config=media::publicConfig(d->current,draft()["macbook"].toMap());
    if(!media::validConfig(config)) return false;
    auto next=d->workspaces;
    next[name]=QVariantMap{{"inventory",inventory(d->screens)},{"config",config},{"key",shortcut}};
    auto prefs=workspaceStore();
    prefs.setValue("profiles",QJsonDocument::fromVariant(next).toJson(QJsonDocument::Compact));
    prefs.sync();
    if(prefs.status()!=QSettings::NoError) return false;
    d->workspaces=next;
    emit draftChanged();emit workspacesChanged();return true;
}
void Panel::removeWorkspace(QString name){
    if(!remote() || !d->workspaces.remove(name)) return;
    workspaceStore().setValue("profiles",QJsonDocument::fromVariant(d->workspaces).toJson(QJsonDocument::Compact));
    emit draftChanged();emit workspacesChanged();
}
bool Panel::loadWorkspace(QString name){
    if(!remote() || busy() || !remoteAvailable() || !remoteLoaded() || !d->workspaces.contains(name)) return false;
    const auto saved=d->workspaces[name].toMap();
    auto config=saved["config"].toMap();
    if(!media::validConfig(config) || !sameDesk(saved["inventory"].toList(),inventory(d->screens))){
        setStatus("Workspace needs its original displays");return false;
    }
    auto rows=config["monitors"].toList();
    for(auto& row:rows){
        auto m=row.toMap();
        rematchManual(m,d->screens);
        row=m;
    }
    config["monitors"]=rows;
    auto next=d->current;
    next.insert(config);
    const auto issue=validate(resolveConfig(next));
    if(!issue.isEmpty()){setStatus(issue);return false;}
    d->current=next;
    updateDraft();
    return true;
}
QStringList Panel::profiles() const { return d->profiles.keys(); }
QString Panel::profile() const { return d->profile; }
QString Panel::status() const { return d->status; }
QString Panel::pin() const { return d->pin; }
QString Panel::stats() const { return d->stats; }
bool Panel::connected() const { return d->connected; }
bool Panel::busy() const { return d->busy; }
bool Panel::hasTray() const { return !remote() && d->local->tray.isVisible(); }
void Panel::addUpdatesMenu(QMenu* menu) {
    if (!remote() && menu && !d->local->menu.actions().isEmpty())
        d->local->menu.insertMenu(d->local->menu.actions().last(), menu);
}

int Panel::centerIndex() const { return roleIndex(d->current["monitors"].toList(), "center"); }
int Panel::macIndex() const { return int(d->current["monitors"].toList().size()); }

QVariantMap Panel::resolveConfig(QVariantMap config) const {
    // The local inventory and inactive desks never enter a session or the wire.
    config.remove("inventory");
    config.remove("desks");
    if (config["viewOnly"].toBool() || config["relative"].toBool()) config["localCursor"] = false;
    auto list = resolve(config["monitors"].toList(), d->screens, d->missingScreens);
    config["monitors"] = list;
    auto mac = config["macbook"].toMap();
    const auto panel = bounds(mac);
    const auto center = bounds(list.value(roleIndex(list, "center")).toMap());
    int x = panel.x(), y = panel.y();
    // Keep the laptop attached to the same edge after a scale or lid change.
    if (x == (center.width() - panel.width()) / 2) x = (center.width() - d->macSize.width()) / 2;
    else if (panel.right() == -1) x = -d->macSize.width();
    if (y == (center.height() - panel.height()) / 2) y = (center.height() - d->macSize.height()) / 2;
    else if (panel.bottom() == -1) y = -d->macSize.height();
    config["macbook"] = QVariantMap{{"x", x}, {"y", y}, {"width", d->macSize.width()},
                                    {"height", d->macSize.height()}, {"enabled", d->macVisible}};
    return config;
}

void Panel::setMacSize(int width, int height) {
    const bool visible = width > 0 && height > 0;
    const auto size = visible ? QSize(width, height) : QSize(1512, 982);
    if (size == d->macSize && visible == d->macVisible) return;
    d->macSize = size;
    d->macVisible = visible;
    // Receiving host dimensions must not trigger a connection restart.
    Q_EMIT draftChanged();
    Q_EMIT validationChanged();
}

QVariantMap Panel::settings() const {
    auto config = d->applied["profiles"].toMap()[d->applied["active"].toString()].toMap();
    config.insert(d->applied["appearance"].toMap());
    return resolveConfig(config);
}
QVariantMap Panel::draft() const {
    auto config = d->current;
    config.insert(d->appearance);
    return resolveConfig(config);
}
QString Panel::validation() const { return validate(settings()); }
QString Panel::draftValidation() const { return validate(draft()); }
QString Panel::validate(const QVariantMap& config) const {
    QSet<QString> assigned;
    QList<QRect> occupied;
    const auto rows = config["monitors"].toList();
    if (d->screens.isEmpty() || rows.size() != d->screens.size() || !validRows(rows))
        return "Select an available screen for each monitor.";
    QSet<QString> deviceNames;
    for (const auto& item : d->screens) {
        const auto name = item.toMap()["name"].toString();
        if ((name.isEmpty() && d->screens.size() > 1) || deviceNames.contains(name))
            return "Screen names must uniquely identify the connected displays.";
        deviceNames.insert(name);
    }
    for (const auto& value : rows) {
        const auto m = value.toMap();
        if (!m["enabled"].toBool()) continue;
        const int codec = config["codec"].toInt();
        if (m["source"] != "windows" && m["yuv444"].toBool() && codec != 0 && codec != 2)
            return "Select Auto or HEVC for 4:4:4.";
        if (!m["present"].toBool())
            return "Select an available screen for each monitor.";
        const QString name = m["screen"].toString();
        if (assigned.contains(name))
            return "Display already assigned. Check Advanced or use Auto map.";
        assigned.insert(name);
        const auto rect = bounds(m);
        const auto area = rect.width() * rect.height();
        if (area > 8300000) return "Limit of 8.3 MP per display.";
        for (const auto& existing : occupied)
            if (rect.intersects(existing))
                return "Move the monitors apart to remove overlap.";
        occupied.append(rect);
    }
    const auto mac = config["macbook"].toMap();
    if (mac["enabled"].toBool()) {
        const auto laptop = bounds(mac);
        for (const auto& existing : occupied)
            if (laptop.intersects(existing))
                return "MacBook overlaps a display. Move it to an edge.";
        occupied.append(laptop);
    }
    if (!connectedTiles(occupied))
        return "Join the display edges so the pointer can move between screens.";
    // A saved HDMI output can disappear with its display. Allow other
    // screens to run silently until that specific audio device returns.
    return {};
}

void Panel::refreshDisplaysIfChanged() {
    if (!remote() && screenInfo() != d->observedScreens) watchScreens();
}

void Panel::watchScreens() {
    if (remote()) return;
    for (auto* s : QGuiApplication::screens()) {
        connect(s, &QScreen::geometryChanged, this, &Panel::refresh, Qt::UniqueConnection);
        connect(s, &QScreen::refreshRateChanged, this, &Panel::refresh, Qt::UniqueConnection);
        connect(s, &QScreen::logicalDotsPerInchChanged, this, &Panel::refresh, Qt::UniqueConnection);
    }
    refresh();
}
void Panel::refresh() {
    if (remote()) return;
    d->observedScreens = screenInfo();
    auto next = sessionInventory(d->screens, d->observedScreens, connected());
    const bool presenceChanged = next.missing != d->missingScreens;
    if (next.screens != d->screens || presenceChanged) {
        const bool changedDesk = inventory(next.screens) != inventory(d->screens);
        d->screens = std::move(next.screens);
        d->missingScreens = std::move(next.missing);
        if (changedDesk) {
            auto refreshProfiles = [&](QVariantMap profiles) {
                for (auto it = profiles.begin(); it != profiles.end(); ++it) {
                    auto profile = it.value().toMap();
                    adapt(profile, d->screens);
                    it.value() = profile;
                }
                return profiles;
            };
            // Reconcile both independently. Hotplug must neither apply a draft
            // nor make a previously clean profile appear edited.
            d->profiles = refreshProfiles(d->profiles);
            d->applied["profiles"] = refreshProfiles(d->applied["profiles"].toMap());
            d->current = d->profiles[d->profile].toMap();
            clearBrightness();
            setLiveFormats({});
        } else if (presenceChanged) {
            auto formats = d->liveFormats;
            for (const auto& entry : settings()["monitors"].toList()) {
                const auto row = entry.toMap();
                if (row["present"].toBool()) continue;
                const auto role = row["role"].toString();
                d->brightness.remove(role);
                formats.remove(role);
            }
            setLiveFormats(formats);
        }
        if (presenceChanged) Q_EMIT stateChanged();
    }
    Q_EMIT devicesChanged();
    Q_EMIT draftChanged();
    Q_EMIT settingsChanged();
}
QVariantMap Panel::snapshot() const {
    return {{"profiles", d->profiles}, {"active", d->profile}, {"appearance", d->appearance}};
}
bool Panel::dirty() const { return d->applied != snapshot(); }
QStringList Panel::editedRoles() const {
    QStringList roles;
    if (!dirty()) return roles;
    const auto previous = settings();
    const auto next = draft();
    QHash<QString, QVariantMap> rows;
    for (const auto& value : previous["monitors"].toList()) {
        const auto row = value.toMap();
        rows.insert(row["role"].toString(), row);
    }
    for (const auto& value : next["monitors"].toList()) {
        const auto row = value.toMap();
        const auto role = row["role"].toString();
        if (row != rows.value(role)) roles.append(role);
    }
    if (previous["macbook"] != next["macbook"]) roles.append("macbook");
    return roles;
}

void Panel::updateDraft() {
    d->profiles[d->profile] = d->current;
    Q_EMIT draftChanged();
}
bool Panel::apply() {
    if (!remoteAvailable() || !remoteLoaded() || busy() || !draftValidation().isEmpty()) return false;
    if (!dirty()) return true;
    if (remote()) {
        Q_EMIT remoteApplyRequested(media::publicConfig(d->current, draft()["macbook"].toMap()));
        return true;
    }
    auto data = d->appearance;
    data["profiles"] = d->profiles;
    data["active"] = d->profile;
    d->local->store.setValue("v1", QJsonDocument::fromVariant(data).toJson(QJsonDocument::Compact));
    d->local->store.sync();
    if (d->local->store.status() != QSettings::NoError) {
        setStatus("Could not save your profile.");
        return false;
    }
    d->applied = snapshot();
    Q_EMIT draftChanged();
    Q_EMIT settingsChanged();
    Q_EMIT applyRequested();
    return true;
}
void Panel::discard() {
    if (remote() && busy()) return;
    d->appearance = d->applied["appearance"].toMap();
    d->profiles = d->applied["profiles"].toMap();
    d->profile = d->applied["active"].toString();
    d->current = d->profiles[d->profile].toMap();
    Q_EMIT draftChanged();
    // A reconnect may have received a conflicting snapshot before marking
    // the editor available. Explicit discard must still request a fresh copy.
    if (remote()) Q_EMIT remoteReloadRequested();
}
void Panel::change(const QString& key, const QVariant& value) {
    if (remote() && busy()) return;
    if (remote() && !d->appearance.contains(key) && key != "codec" &&
        key != "audio" && key != "volume" && key != "outputId") return;
    if (d->appearance.contains(key)) {
        if (key == "language") return;
        else d->appearance[key] = value.toBool();
        // Window appearance is transient on the Mac and never sent to Windows.
        if (remote()) d->applied["appearance"] = d->appearance;
    } else if (key == "host") d->current[key] = value.toString().trimmed().left(255);
    else if (key == "port") d->current[key] = qBound(1, value.toInt(), 65535);
    else if (key == "outputId") d->current[key] = value.toString();
    else if (key == "grace") d->current[key] = qBound(0, value.toInt(), 120);
    else if (key == "codec") d->current[key] = qBound(0, value.toInt(), 3);
    else if (key == "volume") d->current[key] = qBound(0., value.toDouble(), 1.);
    else if (d->current.value(key).typeId() == QMetaType::Bool) d->current[key] = value.toBool();
    else return;
    updateDraft();
}

void Panel::setRates(int target, int fps, int mbps) {
    if ((fps && (fps < 24 || fps > 240)) || (mbps && (mbps < 5 || mbps > 200))) return;
    QVariantMap fields;
    if (fps) fields["fps"] = fps;
    if (mbps) fields["bitrate"] = mbps * Mbps;
    editStreams(target, fields);
}

void Panel::setFormat(int target, const QString& key, bool value) {
    if (key == "yuv444" || key == "hidpi") editStreams(target, {{key, value}});
}

void Panel::setSourcePreset(int index) {
    if (!remote() || busy() || !remoteAvailable() || !remoteLoaded() || index < 0 || index > 3) return;
    auto rows = d->current["monitors"].toList();
    bool firstSide = true;
    bool changed = false;
    for (auto& value : rows) {
        auto row = value.toMap();
        if (!row["enabled"].toBool()) continue;
        const bool center = row["role"] == "center";
        const bool windows = index == 3 || (index == 1 && !center && firstSide) || (index == 2 && center);
        if (!center) firstSide = false;
        const auto source = windows ? QStringLiteral("windows") : QStringLiteral("mac");
        if (row["source"] == source) continue;
        row["source"] = source;
        value = row;
        changed = true;
    }
    if (!changed) return;
    d->current["monitors"] = rows;
    updateDraft();
}

void Panel::copyStreamSettings(const QString& role) {
    const auto rows = d->current["monitors"].toList();
    const int index = roleIndex(rows, role);
    if (index < 0) return;
    const auto source = rows.at(index).toMap();
    if (!source["enabled"].toBool() || source["source"] == "windows") return;
    QVariantMap fields;
    for (auto key : {"fps", "bitrate", "yuv444", "hidpi"}) fields.insert(key, source[key]);
    editStreams(-1, fields);
}

void Panel::editStreams(int target, const QVariantMap& fields) {
    if (busy() || !remoteAvailable() || !remoteLoaded() || target < -1 || target >= macIndex()) return;
    auto rows = d->current["monitors"].toList();
    bool changed = false;
    for (int i = 0; i < rows.size(); ++i) {
        if (target != -1 && target != i) continue;
        auto row = rows.at(i).toMap();
        if (!row["enabled"].toBool() || row["source"] == "windows") continue;
        row.insert(fields);
        if (row == rows.at(i).toMap()) continue;
        rows[i] = row;
        changed = true;
    }
    if (!changed) return;
    d->current["monitors"] = rows;
    updateDraft();
}

void Panel::edit(int i, const QString& key, const QVariant& value) {
    if (remote() && busy()) return;
    const int Mac = macIndex(), Center = centerIndex();
    if (i < 0 || i > Mac || Center < 0) return;
    if (key == "x" || key == "y") {
        const auto tile = i == Mac ? draft()["macbook"].toMap() : d->current["monitors"].toList()[i].toMap();
        moveMonitor(i, key == "x" ? value.toInt() : tile["x"].toInt(),
                     key == "y" ? value.toInt() : tile["y"].toInt(), 0);
        return;
    }
    if (i == Mac) return;
    auto list = d->current["monitors"].toList();
    auto m = list[i].toMap();
    const QRect was = bounds(m);
    if (key == "source" && (value == "mac" || value == "windows")) m[key] = value.toString();
    else if ((key == "enabled" && i != Center) || key == "yuv444" || key == "hidpi" ||
             key == "macInput" || key == "suspend")
        m[key] = value.toBool();
    else if (key == "screen") {
        m[key] = value.toString();
        m["serial"] = QString();
        const int matched = findScreen(d->screens, m[key].toString(), {});
        if (!m[key].toString().isEmpty() && matched >= 0) m["serial"] = uniqueSerial(d->screens, matched);
    } else if (key == "width" || key == "height") m[key] = qBound(640, value.toInt(), 3840) & ~1;
    else if (key == "rotation") {
        const int angle = value.toInt();
        if (angle < 0 || angle >= 360 || angle % 90 != 0) return;
        if ((angle - m[key].toInt()) % 180) m["width"].swap(m["height"]);
        m[key] = angle;
    } else if (key == "fps") m[key] = qBound(24, value.toInt(), 240);
    else if (key == "bitrate") m[key] = qBound(5 * Mbps, value.toInt(), 200 * Mbps);
    else return;
    if (bounds(m).size() != was.size() || key == "enabled") {
        auto laptop = draft()["macbook"].toMap();
        if (key == "enabled") list[i] = m;
        else resizeAttached(list, laptop, i, m);
        if (!fits(list, laptop)) reflow(list, laptop);
        d->current["macbook"] = laptop;
    } else list[i] = m;
    d->current["monitors"] = list;
    updateDraft();
}

QVariantMap Panel::snapMonitor(int i, int x, int y, int tolerance) const {
    if (i < 0 || i > macIndex()) return {};
    x = qBound(-Limit, x, Limit);
    y = qBound(-Limit, y, Limit);
    tolerance = qBound(0, tolerance, 600);
    const auto config = draft();
    auto list = config["monitors"].toList();
    list << config["macbook"];
    const auto size = bounds(list[i].toMap()).size();
    int dx = tolerance + 1, dy = tolerance + 1;
    QVariantMap result;
    for (int j = 0; j < list.size(); ++j) {
        if (i == j || !list[j].toMap()["enabled"].toBool()) continue;
        const auto r = bounds(list[j].toMap());
        // A distant portrait display must not pull a neighbouring pair out of alignment.
        if (x + size.width() < r.x() - tolerance || x > r.right() + 1 + tolerance ||
            y + size.height() < r.y() - tolerance || y > r.bottom() + 1 + tolerance) continue;
        auto alignX = [&](int target, int line) {
            if (qAbs(target - x) < qAbs(dx)) { dx = target - x; result["guideX"] = line; }
        };
        auto alignY = [&](int target, int line) {
            if (qAbs(target - y) < qAbs(dy)) { dy = target - y; result["guideY"] = line; }
        };
        for (int edge : {r.x(), r.right() + 1}) {
            alignX(edge, edge);
            alignX(edge - size.width(), edge);
        }
        for (int edge : {r.y(), r.bottom() + 1}) {
            alignY(edge, edge);
            alignY(edge - size.height(), edge);
        }
        alignX(r.x() + (r.width() - size.width()) / 2, r.x() + r.width() / 2);
        alignY(r.y() + (r.height() - size.height()) / 2, r.y() + r.height() / 2);
    }
    result["x"] = qBound(-Limit, x + (result.contains("guideX") ? dx : 0), Limit);
    result["y"] = qBound(-Limit, y + (result.contains("guideY") ? dy : 0), Limit);
    return result;
}

void Panel::moveMonitor(int i, int x, int y, int tolerance) {
    if (remote() && busy()) return;
    const int Mac = macIndex(), Center = centerIndex();
    if (i < 0 || i > Mac || Center < 0) return;
    const auto point = snapMonitor(i, x, y, tolerance);
    const QPoint target(point["x"].toInt(), point["y"].toInt());
    auto list = d->current["monitors"].toList();
    auto mac = draft()["macbook"].toMap();
    if (i == Center) {
        // Keep the on-wire origin at (0,0) by translating everything else.
        for (int j = 0; j < Mac; ++j) {
            if (j == Center) continue;
            auto tile = list[j].toMap();
            setOrigin(tile, bounds(tile).topLeft() - target);
            list[j] = tile;
        }
        setOrigin(mac, bounds(mac).topLeft() - target);
        d->current["macbook"] = mac;
    } else if (i == Mac) {
        setOrigin(mac, target);
        d->current["macbook"] = mac;
    } else {
        auto tile = list[i].toMap();
        setOrigin(tile, target);
        list[i] = tile;
    }
    d->current["monitors"] = list;
    updateDraft();
}
int Panel::bitrateIndex() const {
    for(int i=0;i<int(sideMbps.size());++i)
        if(withBitrates(d->current,sideMbps[i])==d->current) return i;
    return int(sideMbps.size());
}
bool Panel::bitrateOnly() const {
    return onlyBitratesChanged(settings(),draft());
}
void Panel::selectBitrate(int index) {
    if (remote() && busy()) return;
    if(index<0 || index>=int(sideMbps.size())) return;
    auto next=withBitrates(d->current,sideMbps[index]);
    auto nextRows=next["monitors"].toList();
    const auto oldRows=d->current["monitors"].toList();
    for(int i=0;i<nextRows.size();++i)
        if(oldRows[i].toMap()["source"]=="windows" || !oldRows[i].toMap()["enabled"].toBool()) nextRows[i]=oldRows[i];
    next["monitors"]=nextRows;
    if(next==d->current) return;
    d->current=next;
    updateDraft();
}
int Panel::presetIndex() const {
    const auto list = d->current["monitors"].toList();
    for (int p = 0; p < int(presets.size()); ++p) {
        const auto& spec = presets[p];
        if (spec.codec && d->current["codec"].toInt() != spec.codec) continue;
        bool match = true;
        for (int i = 0; i < list.size(); ++i) {
            const auto m = list[i].toMap();
            if (m["fps"].toInt() != spec.rate(m)) match = false;
        }
        if (match) return p;
    }
    return int(presets.size());
}
void Panel::preset(int index) {
    if (remote() && busy()) return;
    if (index < 0 || index >= int(presets.size())) return;
    const auto& spec = presets[index];
    if (spec.codec) d->current["codec"] = spec.codec;
    auto list = d->current["monitors"].toList();
    for (int i = 0; i < list.size(); ++i) {
        auto m = list[i].toMap();
        if (m["source"] == "windows" || !m["enabled"].toBool()) continue;
        m["fps"] = spec.rate(m);
        list[i] = m;
    }
    d->current["monitors"] = list;
    updateDraft();
}
void Panel::resetLayout() {
    if (remote() && busy()) return;
    d->current["macbook"] = defaults()["macbook"];
    auto list = d->current["monitors"].toList();
    for (int i = 0; i < list.size(); ++i) {
        auto m = list[i].toMap();
        const auto original = defaultRow(m["role"].toString(), int(list.size()), d->screens.value(i).toMap());
        for (auto key : {"width", "height", "rotation"}) m[key] = original[key];
        list[i] = m;
    }
    auto laptop = d->current["macbook"].toMap();
    reflow(list, laptop);
    d->current["macbook"] = laptop;
    d->current["monitors"] = list;
    updateDraft();
}
void Panel::resetMapping() {
    if (busy() || !remoteAvailable() || !remoteLoaded()) return;
    auto rows = d->current["monitors"].toList();
    for (auto& entry : rows) {
        auto row = entry.toMap();
        row["screen"] = QString();
        row["serial"] = QString();
        entry = row;
    }
    d->current["monitors"] = rows;
    updateDraft();
}
bool Panel::saveAs(const QString& name) {
    if (remote()) return false;
    const auto key = name.trimmed();
    if (key.size() > 40 || key.isEmpty() || d->profiles.contains(key) || d->profiles.size() >= MaxProfiles) return false;
    d->profile = key;
    updateDraft();
    return true;
}
void Panel::selectProfile(const QString& name) {
    if (remote()) return;
    if (!d->profiles.contains(name)) return;
    d->profile = name;
    d->current = d->profiles[name].toMap();
    updateDraft();
}
void Panel::deleteProfile() {
    if (remote()) return;
    if (d->profiles.size() <= 1) return;
    d->profiles.remove(d->profile);
    selectProfile(d->profiles.firstKey());
}
bool Panel::setShortcut(int index, int key, int modifiers) {
    if (remote()) return false;
    if (index < 0 || index > 3) return false;
    if (!((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9)
          || (key >= Qt::Key_F1 && key <= Qt::Key_F24))) return false;
    const auto allowed = Qt::ShiftModifier | Qt::AltModifier | Qt::ControlModifier;
    auto mods = Qt::KeyboardModifiers::fromInt(modifiers);
    if (!(mods & allowed) || (mods & ~allowed)) return false;
    const auto seq = QKeySequence(QKeyCombination(mods, Qt::Key(key))).toString(QKeySequence::PortableText);
    auto keys = d->current["hotkeys"].toStringList();
    const int used = keys.indexOf(seq);
    if (used >= 0 && used != index) return false;
    keys[index] = seq;
    d->current["hotkeys"] = keys;
    updateDraft();
    return true;
}
void Panel::remap(int from, int to) {
    if (remote()) return;
    if (from < 1 || from > 255 || to < 1 || to > 255) return;
    auto map = d->current["remap"].toMap();
    const QString key = QString::number(from);
    if (from == to) map.remove(key);
    else map[key] = to;
    d->current["remap"] = map;
    updateDraft();
}

void Panel::toggle() {
    if (canQueueConnection()) {
        if (busy()) Q_EMIT disconnectRequested();
        else if (!dirty()) Q_EMIT connectRequested();
        return;
    }
    if (!remoteAvailable() || !remoteLoaded()) return;
    if (connected() || busy()) Q_EMIT disconnectRequested();
    else if ((remote() && desktopLocked()) || validation().isEmpty()) Q_EMIT connectRequested();
    else show();
}
void Panel::setTrayPeer(QString address) {
    if (!d->background || d->local->peer == address) return;
    d->local->peer = std::move(address);
    updateTray();
}

void Panel::updateTray() {
    if (remote()) return;
    const auto version = QCoreApplication::applicationVersion();
    const auto suffix = version.isEmpty() ? QString() : " " + version;
    if (d->background) {
        auto& local = *d->local;
        auto& menu = local.menu;
        if (menu.actions().isEmpty()) {
            local.summary = menu.addAction(QString());
            local.summary->setEnabled(false);
            local.stop = menu.addAction(QString(), this, &Panel::disconnectRequested);
            auto* permissions=menu.addMenu("Permissions");
            for(QString field: {QString("workspacePeer"),QString("sharingPeer")}){
                auto* action=permissions->addAction(field=="workspacePeer" ? "Allow Windows control" : "Allow clipboard and files");
                action->setCheckable(true);
                connect(permissions,&QMenu::aboutToShow,this,[action,field]{
                    const auto peer=QSettings().value("trusted").toByteArray();
                    action->setEnabled(!peer.isEmpty());
                    action->setChecked(!peer.isEmpty() && QSettings().value(field).toByteArray()==peer);
                });
                connect(action,&QAction::triggered,this,[this,field](bool on){
                    QSettings store;
                    const auto peer=store.value("trusted").toByteArray();
                    if(on && !peer.isEmpty()) store.setValue(field,peer);
                    else store.remove(field);
                    emit workspacePermissionChanged();
                });
            }
            menu.addSeparator();
            menu.addAction("Restart Wireless Dock", this, &Panel::restartRequested);
            menu.addAction("Quit", this, [] { QCoreApplication::quit(); });
        }
        QString status;
        if (desktopLocked()) status = "Windows locked";
        else if (busy()) status = connected() ? "Updating displays" : "Connecting";
        else if (connected()) status = issues().isEmpty() ? "Connected" : "Connected with issues";
        else status = local.peer.isEmpty() ? "Waiting for Mac" : "Mac available";
        if (!local.peer.isEmpty()) status += "  ·  " + local.peer;
        local.summary->setText(status);
        local.stop->setVisible(connected() || busy());
        local.stop->setText(connected() ? "Disconnect displays" : "Cancel connection");
        auto tip = "Wireless Dock" + suffix + "\n" + status;
        if (!connected() && !busy() && !d->status.isEmpty() && d->status != "Offline")
            tip += "\n" + d->status.simplified();
        local.tray.setToolTip(tip.left(127));
        return;
    }
    d->local->tray.setToolTip("Wireless Dock" + suffix + "\n" + d->status.left(100));
    if (d->local->menu.actions().isEmpty()) {
        d->local->menu.addAction("Wireless Dock", this, &Panel::show);
        d->local->menu.addAction(QString(), this, &Panel::toggle);
        d->local->menu.addAction(QString(), this, &Panel::showStats);
        d->local->menu.addSeparator();
        d->local->menu.addAction(QString(), this, [] { QCoreApplication::quit(); });
    }
    auto actions = d->local->menu.actions();
    actions[1]->setText(connected() ? ("Disconnect")
                                  : busy() ? ("Cancel") : ("Connect"));
    actions[1]->setEnabled(connected() || busy() || validation().isEmpty());
    actions[2]->setText("Statistics");
    actions.last()->setText("Quit");
}
} // namespace wd::ui
