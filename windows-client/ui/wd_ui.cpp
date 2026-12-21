// SPDX-License-Identifier: GPL-3.0-only
#include "wd_ui.hpp"
#include "remote_profile.hpp"
#include "../bitrates.hpp"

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
#include <QSystemTrayIcon>
#include <algorithm>
#include <array>
#include <stdexcept>

static void initDockResources() {
    Q_INIT_RESOURCE(wd_ui);
}

namespace wd::ui {
namespace {
constexpr int Center = 1;
constexpr int Mac = 3;
constexpr int MaxProfiles = 32;
constexpr int Mbps = 1000000;
struct Preset {
    int fps[3];
    int codec; // 0 keeps the user's current selection
};
constexpr std::array<Preset, 5> presets{{
    {{45, 60, 45}, 0},
    {{60, 120, 60}, 0},
    {{90, 90, 90}, 0},
    {{120, 120, 120}, 0},
    {{144, 240, 144}, 2}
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
    const auto monitor = [](QString role, int x, int y, int w, int h, int fps, int mbps) {
        return QVariantMap{{"role", role}, {"x", x}, {"y", y}, {"width", w}, {"height", h},
                            {"fps", fps}, {"bitrate", mbps * Mbps}, {"screen", QString()},
                            {"serial", QString()}, {"enabled", true}, {"rotation", role == "right" ? 90 : 0},
                            {"yuv444", false}, {"hidpi", false}};
    };
    return {
        {"host", QString()}, {"port", 49829}, {"autoConnect", false},
        {"viewOnly", false}, {"relative", false}, {"localCursor", false},
        {"audio", true}, {"volume", 1.0}, {"outputId", QString()},
        {"grace", 15}, {"codec", 0}, {"remap", QVariantMap()},
        {"hotkeys", QStringList{"Ctrl+Alt+F12", "Ctrl+Alt+F11", "Ctrl+Alt+F10", "Ctrl+Alt+F9"}},
        {"macbook", QVariantMap{{"x", 204}, {"y", 1080}, {"width", 1512}, {"height", 982}, {"enabled", true}}},
        {"monitors", QVariantList{monitor("left", -1920, 0, 1920, 1080, 60, 30),
                                  monitor("center", 0, 0, 1920, 1080, 120, 60),
                                  monitor("right", 1920, -416, 1080, 1920, 60, 30)}}
    };
}

bool validProfile(const QVariantMap& config) {
    if (config["hotkeys"].toStringList().size() != 4) return false;
    const auto expected = defaults()["monitors"].toList();
    const auto list = config["monitors"].toList();
    if (list.size() != expected.size()) return false;
    for (int i = 0; i < list.size(); ++i) {
        auto mon = list[i].toMap();
        if (mon["role"] != expected[i].toMap()["role"]) return false;
        if (i == Center && (!mon["enabled"].toBool() || mon["x"].toInt() || mon["y"].toInt())) return false;
        for (auto k : {"x", "y"}) if (mon[k].toInt() < -8192 || mon[k].toInt() > 8192) return false;
        for (auto k : {"width", "height"}) if (mon[k].toInt() < 640 || mon[k].toInt() > 3840) return false;
    }
    return true;
}

QRect bounds(const QVariantMap& m) {
    return {m["x"].toInt(), m["y"].toInt(), m["width"].toInt(), m["height"].toInt()};
}

QVariantList screenInfo() {
    auto screens = QGuiApplication::screens();
    std::stable_sort(screens.begin(), screens.end(), [](const QScreen* a, const QScreen* b) {
        return a->geometry().x() < b->geometry().x();
    });
    QVariantList list;
    for (QScreen* s : screens) {
        const auto size = s->size() * s->devicePixelRatio();
        const int orientation = size.width() < size.height() ? 90 : 0;
        const QString label = QString("%1%2×%3  ·  %4 Hz  ·  %5%")
                .arg(s->name().isEmpty() ? QString() : s->name() + "  ·  ").arg(size.width()).arg(size.height()).arg(qRound(s->refreshRate()))
                .arg(qRound(s->devicePixelRatio() * 100));
        list.append(QVariantMap{{"name", s->name()}, {"label", label}, {"serial", s->serialNumber()},
                                {"primary", s == QGuiApplication::primaryScreen()},
                                {"width", size.width()}, {"height", size.height()}, {"orientation", orientation},
                                {"refresh", s->refreshRate()}, {"dpr", s->devicePixelRatio()}});
    }
    return list;
}

// Prefer serial numbers for manual choices. On a three-display desk, an
// explicit assignment must not silently move a different automatic role.
QVariantList resolve(QVariantList monitors, const QVariantList& screens) {
    int primary = 0;
    for (int i = 0; i < screens.size(); ++i)
        if (screens[i].toMap()["primary"].toBool()) primary = i;
    // A three-panel desk can have Windows primary on the left. Keep the 240 Hz
    // middle panel mapped to the Mac primary in spatial order.
    if (screens.size() == 3) primary = 1;
    QSet<int> reserved;
    std::array<int, 3> match{-1, -1, -1};
    for (int i = 0; i < 3; ++i) {
        const auto mon = monitors[i].toMap();
        if (mon["screen"].toString().isEmpty()) continue;
        for (int j = 0; j < screens.size(); ++j) {
            const auto s = screens[j].toMap();
            if ((!mon["serial"].toString().isEmpty() && mon["serial"] == s["serial"]) ||
                (mon["serial"].toString().isEmpty() && mon["screen"] == s["name"])) {
                match[i] = j;
                if (mon["screen"] == s["name"]) break;
            }
        }
        if (match[i] >= 0 && mon["enabled"].toBool()) reserved.insert(match[i]);
    }
    const bool onlyRight = screens.size() == 2 && primary == 0;
    for (int i : {Center, onlyRight ? 2 : 0, onlyRight ? 0 : 2}) {
        auto mon = monitors[i].toMap();
        const bool automatic = mon["screen"].toString().isEmpty();
        if (automatic && screens.size() == 3) {
            match[i] = i;
        } else if (automatic) {
            int best = 100000;
            for (int j = 0; j < screens.size(); ++j) {
                if (reserved.contains(j)) continue;
                int score = qAbs(j - primary);
                if (i == 0 && j >= primary) score += 100;
                if (i == 2 && j <= primary) score += 100;
                if (i != Center && ((i == 2) != (screens[j].toMap()["orientation"].toInt() == 90))) score += 20;
                if (score < best) { match[i] = j; best = score; }
            }
            if (match[i] >= 0) reserved.insert(match[i]);
        }
        mon["autoScreen"] = automatic;
        mon["present"] = match[i] >= 0;
        if (match[i] >= 0) mon["screen"] = screens[match[i]].toMap()["name"];
        mon.remove("serial");
        monitors[i] = mon;
    }
    return monitors;
}
} // namespace

struct Panel::Impl {
    struct Local {
        QSettings store{QSettings::IniFormat, QSettings::UserScope, "WirelessDock", "DockPanel"};
        QMediaDevices devices;
        QMenu menu;
        QSystemTrayIcon tray;
    };
    // These objects are never constructed by the Mac's remote editor.
    std::unique_ptr<Local> local;
    QVariantList remoteOutputs;
    QVariantMap liveFormats;
    bool background = false;
    bool available = false;
    bool loaded = false;
    QVariantMap applied;
    QSize macSize{1512, 982};
    bool macVisible = true;
    QVariantMap profiles;
    QString profile;
    QVariantMap appearance;
    QVariantMap current;
    QVariantList screens;
    QString status, pin, stats;
    struct Readback { QString screen; int percent; };
    QHash<QString, Readback> brightness;
    bool connected = false, busy = false;
    QQuickWindow* window = nullptr;
    std::unique_ptr<QQmlApplicationEngine> engine;
};

Panel::Panel(QObject* parent, bool remoteEditor, bool background) : QObject(parent), d(std::make_unique<Impl>()) {
    d->background = background && !remoteEditor;
    QVariantMap stored;
    if (!remoteEditor) {
        d->local = std::make_unique<Impl::Local>();
        d->screens = screenInfo();
        stored = QJsonDocument::fromJson(d->local->store.value("v1").toByteArray()).toVariant().toMap();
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
                m["rotation"] = i == 2 ? 90 : 0;
                if (i == 2 && m["width"].toInt() == 1920 && m["height"].toInt() == 1080) {
                    m["width"] = 1080;
                    m["height"] = 1920;
                    if (m["y"].toInt() == 0) m["y"] = -416;
                }
            }
            // Profiles with rotation can also predate per-display text options.
            for (auto key : {"yuv444", "hidpi"})
                if (!m.contains(key)) m[key] = false;
            rows[i] = m;
        }
        map["monitors"] = rows;
        d->profiles[it.key()] = map;
    }
    if (d->profiles.isEmpty()) {
        auto config = defaults();
        auto monitors = config["monitors"].toList();
        const auto resolved = resolve(monitors, d->screens);
        for (int i : {0, 2}) {
            auto m = monitors[i].toMap();
            m["enabled"] = resolved[i].toMap()["present"];
            monitors[i] = m;
        }
        if (d->screens.size()==3) {
            for(int i=0;i<3;i++){
                auto m=monitors[i].toMap();
                m["fps"]=90;
                m["bitrate"]=45000000;
                monitors[i]=m;
            }
        }
        config["monitors"] = monitors;
        d->profiles["Home"] = config;
    }
    d->profile = stored["active"].toString();
    if (!d->profiles.contains(d->profile)) d->profile = d->profiles.firstKey();
    d->current = d->profiles[d->profile].toMap();
    d->applied = snapshot();
    const auto icon = logo();
    connect(this, &Panel::settingsChanged, this, &Panel::validationChanged);
    connect(this, &Panel::draftChanged, this, &Panel::brightnessChanged);
    if (!remote()) {
        connect(qApp, &QGuiApplication::screenAdded, this, &Panel::watchScreens);
        connect(qApp, &QGuiApplication::screenRemoved, this, &Panel::watchScreens);
        connect(qApp, &QGuiApplication::primaryScreenChanged, this, &Panel::refresh);
        connect(&d->local->devices, &QMediaDevices::audioOutputsChanged, this, &Panel::refresh);
        connect(this, &Panel::validationChanged, this, &Panel::updateTray);
        connect(this, &Panel::stateChanged, this, &Panel::updateTray);
        watchScreens();
        if (QSystemTrayIcon::isSystemTrayAvailable()) {
            d->local->tray.setIcon(icon);
            d->local->tray.setContextMenu(&d->local->menu);
            if (!d->background) connect(&d->local->tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
                if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) show();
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
}

Panel::~Panel() = default;
bool Panel::remote() const { return !d->local; }
bool Panel::remoteAvailable() const { return !remote() || d->available; }
bool Panel::remoteLoaded() const { return !remote() || d->loaded; }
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
    for (int i = 0; i < rows.size(); ++i) {
        auto row = rows[i].toMap();
        const auto requested = incoming[i].toMap();
        if (!requested["screen"].toString().isEmpty() &&
            (requested["screen"] != row["screen"] || requested["serial"] != row["serial"])) {
            bool found = false;
            for (const auto& device : d->screens) {
                const auto screen = device.toMap();
                if (requested["screen"] == screen["name"] && requested["serial"] == screen["serial"]) found = true;
            }
            if (!found) return reject("Display no longer available on PC");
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

void Panel::show() {
    if (!d->window) return;
    if (remote()) d->window->setProperty("page", 0);
    if (!remote() && screenInfo() != d->screens) watchScreens();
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
void Panel::setConnected(bool value) {
    d->connected = value;
    if (value) {
        d->pin.clear();
        if (!remote()) { d->busy = false; if (d->window) d->window->hide(); }
    }
    else clearBrightness();
    Q_EMIT stateChanged();
}
void Panel::setBusy(bool value) {
    d->busy = value;
    if (!value) d->pin.clear();
    Q_EMIT stateChanged();
}

void Panel::setBrightness(QString role, int percent) {
    if (!connected() || !remoteAvailable()) return;
    if (percent < 0 || percent > 100) {
        if (d->brightness.remove(role)) Q_EMIT brightnessChanged();
        return;
    }
    for (const auto& entry : settings()["monitors"].toList()) {
        const auto m = entry.toMap();
        if (m["role"] != role || !m["present"].toBool() || !m["enabled"].toBool()) continue;
        const auto screen = m["screen"].toString();
        const auto old = d->brightness.constFind(role);
        if (old != d->brightness.cend() && old->screen == screen && old->percent == percent) return;
        d->brightness.insert(role, {screen, percent});
        Q_EMIT brightnessChanged();
        return;
    }
}
void Panel::clearBrightness() {
    if (d->brightness.isEmpty()) return;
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
void Panel::requestBrightness(QString role, int percent) {
    if (!remoteAvailable() || busy() || percent < 0 || percent > 100) return;
    const auto readings = brightness();
    if (readings.contains(role) && readings[role].toInt() != percent)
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
QStringList Panel::profiles() const { return d->profiles.keys(); }
QString Panel::profile() const { return d->profile; }
QString Panel::status() const { return d->status; }
QString Panel::pin() const { return d->pin; }
QString Panel::stats() const { return d->stats; }
bool Panel::connected() const { return d->connected; }
bool Panel::busy() const { return d->busy; }
bool Panel::hasTray() const { return !remote() && d->local->tray.isVisible(); }

QVariantMap Panel::resolveConfig(QVariantMap config) const {
    if (config["viewOnly"].toBool() || config["relative"].toBool()) config["localCursor"] = false;
    auto list = resolve(config["monitors"].toList(), d->screens);
    config["monitors"] = list;
    auto mac = config["macbook"].toMap();
    const auto panel = bounds(mac);
    const auto center = bounds(list[Center].toMap());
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
    int total = 0;
    for (const auto& value : config["monitors"].toList()) {
        const auto m = value.toMap();
        if (!m["enabled"].toBool()) continue;
        const int codec = config["codec"].toInt();
        if (m["yuv444"].toBool() && codec != 0 && codec != 2)
            return "Select Auto or HEVC for 4:4:4.";
        if (!m["present"].toBool())
            return "Select an available screen for each monitor.";
        const QString name = m["screen"].toString();
        if (assigned.contains(name))
            return "Display already assigned. Check Advanced or use Auto map.";
        assigned.insert(name);
        const auto rect = bounds(m);
        const auto area = rect.width() * rect.height();
        total += area;
        if (area > 8300000 || total > 12500000)
            return "Limit of 8.3 MP per display and 12.5 MP per session.";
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
    // A continuous work area must have a non-zero shared edge, not just a corner.
    QSet<int> joined{0};
    for (int pass = 0; pass < occupied.size(); ++pass)
        for (int i = 0; i < occupied.size(); ++i)
            for (int j = 0; j < occupied.size(); ++j)
                if (joined.contains(i) &&
                    (occupied[i].adjusted(-1, 0, 1, 0).intersects(occupied[j]) ||
                     occupied[i].adjusted(0, -1, 0, 1).intersects(occupied[j]))) joined.insert(j);
    if (joined.size() != occupied.size())
        return "Join the display edges so the pointer can move between screens.";
    if (!config["outputId"].toString().isEmpty() && config["audio"].toBool()) {
        for (const auto& item : outputs()) if (item.toMap()["id"] == config["outputId"]) return {};
        return "Select an available audio device.";
    }
    return {};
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
    const auto screens = screenInfo();
    if (screens != d->screens) clearBrightness();
    d->screens = screens;
    Q_EMIT devicesChanged();
    Q_EMIT draftChanged();
    Q_EMIT settingsChanged();
}
QVariantMap Panel::snapshot() const {
    return {{"profiles", d->profiles}, {"active", d->profile}, {"appearance", d->appearance}};
}
bool Panel::dirty() const { return d->applied != snapshot(); }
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

namespace {
// Resize a tile about its edge touching the center. For changes to the center
// itself preserve neighbouring attachments, including a centered laptop.
QRect reattach(QRect tile, QSize size, QRect oldCenter, QRect center) {
    int x = tile.x(), y = tile.y();
    if (tile.right() + 1 == oldCenter.x()) x = center.x() - size.width();
    else if (tile.x() == oldCenter.right() + 1) x = center.right() + 1;
    else if (tile.x() == (oldCenter.width() - tile.width()) / 2) x = (center.width() - size.width()) / 2;
    if (tile.bottom() + 1 == oldCenter.y()) y = center.y() - size.height();
    else if (tile.y() == oldCenter.bottom() + 1) y = center.bottom() + 1;
    else if (tile.y() == (oldCenter.height() - tile.height()) / 2) y = (center.height() - size.height()) / 2;
    return QRect(QPoint(x, y), size);
}
void setOrigin(QVariantMap& tile, QPoint p) {
    tile["x"] = qBound(-8192, p.x(), 8192);
    tile["y"] = qBound(-8192, p.y(), 8192);
}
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

void Panel::editStreams(int target, const QVariantMap& fields) {
    if (busy() || !remoteAvailable() || !remoteLoaded() || target < -1 || target >= Mac) return;
    auto rows = d->current["monitors"].toList();
    bool changed = false;
    for (int i = 0; i < rows.size(); ++i) {
        if (target != -1 && target != i) continue;
        auto row = rows.at(i).toMap();
        if (!row["enabled"].toBool()) continue;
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
    if (i < 0 || i > Mac) return;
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
    const QRect center = bounds(list[Center].toMap());
    if ((key == "enabled" && i != Center) || key == "yuv444" || key == "hidpi")
        m[key] = value.toBool();
    else if (key == "screen") {
        m[key] = value.toString();
        m["serial"] = QString();
        for (const auto& item : d->screens)
            if (item.toMap()["name"] == m[key] && !m[key].toString().isEmpty()) m["serial"] = item.toMap()["serial"];
    } else if (key == "width" || key == "height") m[key] = qBound(640, value.toInt(), 3840) & ~1;
    else if (key == "rotation") {
        const int angle = value.toInt();
        if (angle < 0 || angle >= 360 || angle % 90 != 0) return;
        if ((angle - m[key].toInt()) % 180) m["width"].swap(m["height"]);
        m[key] = angle;
    } else if (key == "fps") m[key] = qBound(24, value.toInt(), 240);
    else if (key == "bitrate") m[key] = qBound(5 * Mbps, value.toInt(), 200 * Mbps);
    else return;
    if (bounds(m).size() != was.size()) {
        if (i == Center) {
            for (int j : {0, 2, Mac}) {
                auto tile = j == Mac ? draft()["macbook"].toMap() : list[j].toMap();
                const auto before = bounds(tile);
                setOrigin(tile, reattach(before, before.size(), center, bounds(m)).topLeft());
                if (j == Mac) d->current["macbook"] = tile;
                else list[j] = tile;
            }
        } else setOrigin(m, reattach(was, bounds(m).size(), center, center).topLeft());
    }
    list[i] = m;
    d->current["monitors"] = list;
    updateDraft();
}

QVariantMap Panel::snapMonitor(int i, int x, int y, int tolerance) const {
    if (i < 0 || i > Mac) return {};
    x = qBound(-8192, x, 8192);
    y = qBound(-8192, y, 8192);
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
    result["x"] = qBound(-8192, x + (result.contains("guideX") ? dx : 0), 8192);
    result["y"] = qBound(-8192, y + (result.contains("guideY") ? dy : 0), 8192);
    return result;
}

void Panel::moveMonitor(int i, int x, int y, int tolerance) {
    if (remote() && busy()) return;
    if (i < 0 || i > Mac) return;
    const auto point = snapMonitor(i, x, y, tolerance);
    const QPoint target(point["x"].toInt(), point["y"].toInt());
    auto list = d->current["monitors"].toList();
    auto mac = draft()["macbook"].toMap();
    if (i == Center) {
        // Keep the on-wire origin at (0,0) by translating everything else.
        for (int j : {0, 2}) {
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
            if (m["fps"].toInt() != spec.fps[i]) match = false;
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
        m["fps"] = spec.fps[i];
        list[i] = m;
    }
    d->current["monitors"] = list;
    updateDraft();
}
void Panel::resetLayout() {
    if (remote() && busy()) return;
    d->current["macbook"] = defaults()["macbook"];
    auto list = d->current["monitors"].toList();
    const auto original = defaults()["monitors"].toList();
    for (int i = 0; i < list.size(); ++i) {
        auto m = list[i].toMap();
        for (auto key : {"x", "y", "width", "height", "rotation"}) m[key] = original[i].toMap()[key];
        list[i] = m;
    }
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
    if (!remoteAvailable() || !remoteLoaded()) return;
    if (connected() || busy()) Q_EMIT disconnectRequested();
    else if (validation().isEmpty()) Q_EMIT connectRequested();
    else show();
}
void Panel::updateTray() {
    if (remote()) return;
    d->local->tray.setToolTip("Wireless Dock\n" + d->status.left(100));
    if (d->background) {
        auto& menu = d->local->menu;
        if (menu.actions().isEmpty()) {
            menu.addAction(QString())->setEnabled(false);
            menu.addAction(QString(), this, &Panel::disconnectRequested);
            menu.addSeparator();
            menu.addAction(QString(), this, [] { QCoreApplication::quit(); });
        }
        const auto actions = menu.actions();
        QString summary = d->status.simplified().left(96);
        if (summary.isEmpty())
            summary = connected() ? ("Connected") : ("Disconnected");
        actions[0]->setText("Wireless Dock  ·  " + summary.replace("&", "&&"));
        actions[1]->setVisible(connected());
        actions[1]->setText("Disconnect displays");
        actions[3]->setText("Quit");
        return;
    }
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
    actions[4]->setText("Quit");
}
} // namespace wd::ui
