// SPDX-License-Identifier: GPL-3.0-only
#include "wd_ui.hpp"
#include "monitor_profile.hpp"
#include "remote_profile.hpp"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QMenu>
#include <QJsonDocument>
#include <QScreen>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#define CHECK(expression) do { if (!(expression)) { \
    qCritical() << "Failed at line" << __LINE__ << #expression; return 1; \
} } while (false)

namespace {
QQuickItem* findItem(QQuickItem* root, const QString& name) {
    if (root->objectName() == name) return root;
    for (auto* child : root->childItems())
        if (auto* result = findItem(child, name)) return result;
    return nullptr;
}
}

static QVariantMap wireCopy(const QVariantMap& value) {
    // All numbers and lists must survive the same JSON boundary as the real PC.
    const auto json = QJsonDocument::fromVariant(value).toJson(QJsonDocument::Compact);
    return QJsonDocument::fromJson(json).toVariant().toMap();
}

static int liveInventoryTests() {
    using namespace wd::ui::monitor;
    auto display = [](int connector, QString serial = {}) {
        const auto name = QStringLiteral("\\\\.\\DISPLAY%1").arg(connector);
        return QVariantMap{{"name",name}, {"serial",serial}, {"label",name}, {"primary",connector==1},
            {"width",1920}, {"height",1080}, {"orientation",0}, {"refresh",120.}, {"dpr",1.}};
    };
    const QVariantList four{display(3),display(1),display(2),display(4)};
    const auto three = four.mid(1);
    QVariantMap laptop{{"x",204},{"y",1080},{"width",1512},{"height",982},{"enabled",true}};
    QVariantMap profile{{"audio",true},{"outputId",QString()},{"volume",1.},{"codec",2},{"macbook",laptop}};
    adapt(profile,four);
    auto rows = profile["monitors"].toList();
    for (int i=0; i<rows.size(); ++i) {
        auto row = rows.at(i).toMap();
        row["source"] = i==0 || i==3 ? "windows" : "mac";
        row["fps"] = 120;
        row["yuv444"] = true;
        rows[i] = row;
    }
    profile["monitors"] = rows;
    auto old = QVariantMap{{"macbook",laptop}};
    adapt(old,three);
    auto oldRows = old["monitors"].toList();
    for (const auto& row : oldRows) CHECK(row.toMap()["rotation"] == 0);
    auto tv = oldRows.at(2).toMap();
    tv["source"] = "windows";
    oldRows[2] = tv;
    old["monitors"] = oldRows;
    profile["desks"] = QVariantList{old};

    auto offline = profile;
    adapt(offline,three);
    CHECK(offline["monitors"].toList() == oldRows);
    CHECK(roleIndex(oldRows,"center") == 1 && roleIndex(rows,"center") == 1);
    const auto before = resolve(rows,four);
    CHECK(before[0].toMap()["role"] == "left" && before[0].toMap()["source"] == "windows");
    CHECK(before[2].toMap()["role"] == "right" && before[2].toMap()["source"] == "mac");
    CHECK(before[3].toMap()["role"] == "display4" && before[3].toMap()["source"] == "windows");
    for (int removed=0; removed<4; ++removed) {
        auto physical = four;
        physical.removeAt(removed);
        const auto lost = sessionInventory(four,physical,true);
        CHECK(lost.screens == four && lost.missing == QSet<int>{removed});
        const auto active = resolve(rows,lost.screens,lost.missing);
        for (int i=0; i<4; ++i) {
            auto expected = before[i].toMap();
            expected["present"] = i!=removed;
            CHECK(active[i] == expected);
        }
        const QVariantMap packet{{"profile","Desk"},{"screens",lost.screens},{"outputs",QVariantList{}},
            {"config",wd::ui::media::publicConfig(profile,laptop)},{"brightness",QVariantMap{}}};
        CHECK(wd::ui::media::validSnapshot(wireCopy(packet)));
        const auto returned = sessionInventory(lost.screens,four,true);
        CHECK(returned.missing.isEmpty() && resolve(rows,returned.screens,returned.missing) == before);
        const auto stopped = sessionInventory(lost.screens,physical,false);
        CHECK(stopped.missing.isEmpty() && stopped.screens == physical);
    }

    auto swapped = three;
    swapped.swapItemsAt(0,1);
    CHECK(sessionInventory(four,swapped,true).screens == four);
    const auto two = sessionInventory(four,four.mid(2),true);
    CHECK(two.missing == (QSet<int>{0,1}));
    const auto empty = sessionInventory(two.screens,{},true);
    CHECK(empty.missing.size() == 4 && empty.screens == four);
    CHECK(sessionInventory(empty.screens,four,true).missing.isEmpty());
    CHECK(sessionInventory(three,four,true).screens == four);
    auto replacement = three;
    replacement[1] = display(5);
    CHECK(sessionInventory(four,replacement,true).screens == replacement);
    replacement[1] = display(2,"different-panel");
    CHECK(sessionInventory(four,replacement,true).screens == replacement);
    const QVariantList duplicate{display(3,"123"),display(1,"123"),display(2,"456"),display(4)};
    CHECK(sessionInventory(duplicate,duplicate.mid(1),true).missing == QSet<int>{0});
    auto renamed = duplicate.mid(1);
    renamed[1] = display(9,"456");
    const auto tracked = sessionInventory(duplicate,renamed,true);
    CHECK(tracked.missing == QSet<int>{0} && tracked.screens[2] == renamed[1]);

    auto manual = rows;
    auto manualLeft = manual.at(0).toMap();
    manualLeft["screen"] = four[1].toMap()["name"];
    manual[0] = manualLeft;
    auto manualCenter = manual.at(1).toMap();
    manualCenter["screen"] = four[0].toMap()["name"];
    manual[1] = manualCenter;
    auto live = sessionInventory(four,three,true);
    const auto resolved = resolve(manual,live.screens,live.missing);
    CHECK(resolved[0].toMap()["present"].toBool() && !resolved[1].toMap()["present"].toBool());
    return 0;
}

static int remoteTests() {
    using wd::ui::Panel;
    QTemporaryDir pcPreferences, mirrorPreferences;
    CHECK(pcPreferences.isValid() && mirrorPreferences.isValid());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, pcPreferences.path());
    CHECK(liveInventoryTests() == 0);
    const auto beforeWindows = QGuiApplication::allWindows();
    const auto beforeWidgets = QApplication::allWidgets();
    Panel pc(nullptr, false, true);
    pc.show();
    pc.showStats();
    pc.setPin("1234");
    pc.setConnected(true);
    pc.setBrightness("center", 48);
    pc.setTrayPeer("192.0.2.1");
    pc.setStatus("PC connected");
    CHECK(pc.pin().isEmpty() && pc.connected());
    for (auto* window : QGuiApplication::allWindows())
        CHECK(!qobject_cast<QQuickWindow*>(window) || beforeWindows.contains(window));
    QMenu* menu = nullptr;
    for (auto* widget : QApplication::allWidgets()) {
        auto* candidate = qobject_cast<QMenu*>(widget);
        if (!beforeWidgets.contains(widget) && candidate && candidate->actions().size() == 6 &&
            candidate->actions()[0]->text() == "Connected  ·  192.0.2.1") menu = candidate;
    }
    CHECK(menu && !menu->actions()[0]->isEnabled() && menu->actions()[1]->isVisible());
    QSignalSpy trayDisconnect(&pc, &Panel::disconnectRequested);
    menu->actions()[1]->trigger();
    CHECK(trayDisconnect.count() == 1);
    pc.setConnected(false);
    CHECK(!menu->actions()[1]->isVisible());
    CHECK(menu->actions()[0]->text()=="Mac available  ·  192.0.2.1");
    pc.setTrayPeer({});
    CHECK(menu->actions()[0]->text()=="Waiting for Mac");
    QSignalSpy restart(&pc, &Panel::restartRequested);
    CHECK(menu->actions()[4]->text()=="Restart Wireless Dock");
    menu->actions()[4]->trigger();
    CHECK(restart.count()==1 && !pc.settingsWindow());
    pc.change("host", "pc-private.invalid");
    pc.change("port", 49900);
    pc.change("autoConnect", true);
    pc.change("relative", true);
    pc.change("grace", 82);
    pc.remap(91, 162);
    pc.edit(0, "screen", "Left");
    CHECK(pc.saveAs("Studio"));
    CHECK(pc.apply());
    pc.setConnected(true);
    QSignalSpy rebind(&pc, &Panel::settingsChanged);
    auto* unchanged = QGuiApplication::primaryScreen();
    unchanged->geometryChanged(unchanged->geometry());
    CHECK(rebind.count() == 1);
    pc.setBrightness("center", 48);
    auto packet = wireCopy(pc.remoteSnapshot());
    CHECK(packet.size() == 5 && packet["profile"] == "Studio");
    auto config = packet["config"].toMap();
    CHECK(config.size() == 6 && config["monitors"].toList().size() == 3);
    CHECK(config["monitors"].toList()[1].toMap()["screen"].toString().isEmpty());
    CHECK(config["monitors"].toList()[0].toMap()["screen"] == "Left");
    CHECK(!config.contains("host") && !config.contains("hotkeys") && !config.contains("relative"));
    CHECK(!QJsonDocument::fromVariant(packet).toJson().contains("pc-private.invalid"));
    QString error;
    pc.setBusy(true);
    CHECK(!pc.applyRemote(config, error) && !error.isEmpty());
    pc.setBusy(false);
    pc.change("host", "local-edits.invalid");
    CHECK(!pc.applyRemote(config, error) && !error.isEmpty());
    CHECK(pc.draft()["host"] == "local-edits.invalid" && pc.remoteSnapshot()["config"] == config);
    pc.discard();
    const auto original = pc.settings();
    QSignalSpy applied(&pc, &Panel::applyRequested);
    auto bad = config;
    bad["autoConnect"] = false;
    CHECK(!pc.applyRemote(bad, error));
    bad = config;
    bad["outputId"] = "missing-device";
    CHECK(!pc.applyRemote(bad, error));
    bad = config;
    bad["volume"] = 1.1;
    CHECK(!pc.applyRemote(bad, error));
    bad = config;
    auto mac = bad["macbook"].toMap();
    mac["width"] = 1600;
    bad["macbook"] = mac;
    CHECK(!pc.applyRemote(bad, error));
    const QVariantMap cases{{"unknown", true}, {"screen", "missing-display"},
                                {"fps", 90.5}, {"role", "right"}, {"bitrate", 220000000},
                                {"y", 1}, {"width", 1921}, {"enabled", false}};
    for (const auto& pair : cases.keys()) {
        bad = config;
        auto rows = config["monitors"].toList();
        auto row = rows[1].toMap();
        row[pair] = cases[pair];
        rows[1] = row;
        bad["monitors"] = rows;
        CHECK(!pc.applyRemote(wireCopy(bad), error) && !error.isEmpty());
    }
    CHECK(!pc.dirty() && pc.settings() == original && applied.isEmpty());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, mirrorPreferences.path());
    {
        Panel mirror(nullptr, true);
        mirror.show();
        QTest::qWait(100);
        auto* w = qobject_cast<QQuickWindow*>(QGuiApplication::focusWindow());
        CHECK(w && w->isVisible());
        w->resize(1180, 850);
        auto item = [w](const QString& name) { return findItem(w->contentItem(), name); };
        auto click = [&](const QString& name) {
            auto* control = item(name);
            if (!control) qFatal("Missing visual control %s", qPrintable(name));
            const auto pt = control->mapToScene(control->boundingRect().center()).toPoint();
            QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, pt);
            QTest::qWait(50);
        };
        auto choose = [&](const QString& name, int row) {
            click(name);
            QTest::keyClick(w, Qt::Key_Home);
            for (int n = 0; n < row; ++n) QTest::keyClick(w, Qt::Key_Down);
            QTest::keyClick(w, Qt::Key_Return);
            QTest::qWait(70);
        };
        auto shot = [w](const QString& name) {
            QTest::qWait(160);
            if (qEnvironmentVariableIsSet("WD_UI_SCREENSHOTS")) w->grabWindow().save(name + ".png");
        };
        CHECK(!mirror.hasTray() && mirror.displays().isEmpty() && mirror.outputs().isEmpty());
        CHECK(!mirror.remoteLoaded() && !item("connectButton")->isEnabled());
        mirror.setCanQueueConnection(true);
        CHECK(item("connectButton")->isEnabled());
        mirror.setBusy(true);
        CHECK(item("connectButton")->isEnabled() && item("connectButton")->property("text")=="Cancel");
        mirror.setBusy(false);
        mirror.setCanQueueConnection(false);
        click("tab2");
        CHECK(item("macClipboard")->isVisible() && item("languageKey")->isEnabled());
        CHECK(item("bringWindow")->isVisible() && item("openHere")->isVisible());
        CHECK(item("scrollMode")->property("currentIndex")==0);
        CHECK(!item("applyButton")->isVisible() && !item("discardButton")->isVisible());
        click("tab0");
        auto badPacket = packet;
        badPacket["config"] = bad;
        CHECK(!mirror.loadRemote(badPacket, true));
        CHECK(mirror.loadRemote(packet));
        mirror.setRemoteAvailable(true);
        mirror.setPin("1234");
        CHECK(mirror.pin().isEmpty() && !item("profiles")->isVisible() && item("tab2")->isVisible());
        CHECK(!mirror.dirty() && w->title() == "Wireless Dock");
        CHECK(!mirror.saveAs("Guest") && !mirror.setShortcut(0, Qt::Key_A, Qt::ControlModifier));
        mirror.change("host", "unexpected");
        mirror.change("autoConnect", true);
        CHECK(!mirror.dirty() && !mirror.applyRemote(config, error));
        CHECK(mirror.profile() == "Studio" && mirror.displays() == pc.displays());
        {
            auto locked = packet;
            auto config = locked["config"].toMap();
            config["monitors"] = config["monitors"].toList().mid(1,1);
            locked["config"] = config;
            locked["screens"] = QVariantList{};
            QSignalSpy queued(&mirror, &Panel::connectRequested);
            QSignalSpy canceled(&mirror, &Panel::disconnectRequested);
            CHECK(mirror.loadRemote(locked, true) && !mirror.validation().isEmpty());
            CHECK(!item("connectButton")->isEnabled());
            mirror.setDesktopLocked(true);
            CHECK(item("connectButton")->isEnabled());
            click("connectButton");
            CHECK(queued.count() == 1);
            mirror.setBusy(true);
            CHECK(item("connectButton")->isEnabled() && item("connectButton")->property("text") == "Cancel");
            click("connectButton");
            CHECK(canceled.count() == 1);
            mirror.setBusy(false);
            mirror.setDesktopLocked(false);
            CHECK(mirror.loadRemote(packet, true));
        }
        QSignalSpy start(&mirror, &Panel::connectRequested);
        QSignalSpy stop(&mirror, &Panel::disconnectRequested);
        QSignalSpy requests(&mirror, &Panel::remoteApplyRequested);
        QSignalSpy changed(&mirror, &Panel::settingsChanged);
        QSignalSpy localApply(&mirror, &Panel::applyRequested);
        QSignalSpy reload(&mirror, &Panel::remoteReloadRequested);
        QSignalSpy dimmer(&mirror, &Panel::brightnessRequested);
        click("connectButton");
        CHECK(start.count() == 1);
        mirror.setConnected(true);
        CHECK(w->isVisible() && mirror.brightness()["center"] == 48);
        mirror.requestBrightness("center", 57);
        CHECK(dimmer.count() == 1 && dimmer[0][1] == 57);
        click("connectButton");
        CHECK(stop.count() == 1);
        mirror.setLiveFormats({
            {"left", QVariantMap{{"yuv444",false},{"hidpi",false}}},
            {"center", QVariantMap{{"yuv444",true},{"hidpi",false}}},
            {"right", QVariantMap{{"yuv444",true},{"hidpi",true}}}
        });
        CHECK(item("liveFormat0")->property("text").toString().contains("4:2:0"));
        CHECK(item("liveFormat2")->property("text").toString().contains("2×"));
        {
            const auto prior = mirror.draft()["monitors"].toList();
            click("display2");
            choose("fps", 4);
            choose("bitrate", 5);
            choose("yuv444", 1);
            choose("hidpi", 1);
            const auto edited = mirror.draft()["monitors"].toList();
            CHECK(edited[0] == prior[0] && edited[1] == prior[1] && edited[2] != prior[2]);
            CHECK(mirror.editedRoles() == QStringList{"right"});
            CHECK(item("draftSummary")->property("text").toString().contains("Right"));
            CHECK(edited[2].toMap()["fps"] == 120 && edited[2].toMap()["bitrate"] == 60000000);
            CHECK(edited[2].toMap()["yuv444"].toBool() && edited[2].toMap()["hidpi"].toBool());
            shot("remoteIndividual");
            mirror.edit(0,"source","windows");
            mirror.edit(1,"fps",60);
            const auto native = mirror.draft()["monitors"].toList()[0];
            mirror.copyStreamSettings("right");
            CHECK(mirror.draft()["monitors"].toList()[0] == native);
            CHECK(mirror.draft()["monitors"].toList()[1].toMap()["fps"] == 120);
            CHECK(mirror.loadRemote(packet, true));
            CHECK(mirror.editedRoles().isEmpty());
            click("display1");
        }
        click("allStreams");
        choose("presets", 9);
        CHECK(item("all_bitrate")->property("displayText") == "Mixed");
        shot("remoteBulk");
        click("doneStreams");
        CHECK(item("bitrate")->property("displayText") == "90 Mbps");
        CHECK(mirror.dirty() && mirror.bitrateOnly() && mirror.bitrateIndex() == 1);
        shot("remoteMixed");
        click("applyButton");
        CHECK(requests.count() == 1 && mirror.dirty());
        const auto sent = mirror.draft();
        mirror.setBusy(true);
        CHECK(!item("bitrate")->isEnabled() && !item("applyButton")->isEnabled());
        CHECK(!item("discardButton")->isEnabled() && !item("connectButton")->isEnabled());
        mirror.setRates(-1, 120, 60);
        mirror.setFormat(0, "yuv444", true);
        mirror.edit(1, "fps", 144);
        mirror.selectBitrate(0);
        mirror.change("volume", 0.1);
        mirror.discard();
        CHECK(mirror.draft() == sent && !mirror.apply() && !mirror.loadRemote(packet));
        CHECK(requests.count() == 1 && reload.isEmpty());
        auto message = wireCopy(requests[0][0].toMap());
        CHECK(message["monitors"].toList()[1].toMap()["bitrate"] == 90000000);
        CHECK(pc.applyRemote(message, error));
        CHECK(error.isEmpty() && applied.count() == 1 && pc.bitrateIndex() == 1);
        CHECK(pc.settings()["host"] == original["host"] && pc.settings()["remap"] == original["remap"]);
        CHECK(pc.settings()["relative"].toBool() && pc.settings()["autoConnect"].toBool());
        packet = wireCopy(pc.remoteSnapshot());
        CHECK(!mirror.loadRemote(packet));
        CHECK(mirror.loadRemote(packet, true) && !mirror.dirty());
        mirror.setBusy(false);
        CHECK(changed.isEmpty() && localApply.isEmpty());
        click("display2");
        choose("rotation", 2);
        CHECK(mirror.draft()["monitors"].toList()[2].toMap()["rotation"] == 180);
        const auto unsaved = mirror.draft();
        mirror.setRemoteAvailable(false);
        CHECK(!mirror.apply() && !item("applyButton")->isEnabled() && !item("connectButton")->isEnabled());
        mirror.toggle();
        CHECK(stop.count() == 1 && requests.count() == 1 && mirror.draft() == unsaved);
        auto changedDevices = packet;
        changedDevices["screens"] = QVariantList{};
        CHECK(!mirror.loadRemote(changedDevices) && mirror.draft() == unsaved);
        CHECK(item("discardButton")->isEnabled());
        click("discardButton");
        CHECK(reload.count() == 1 && !mirror.dirty());
        CHECK(mirror.loadRemote(packet));
        mirror.setRemoteAvailable(true);
        const auto stable = mirror.draft();
        QSignalSpy mutations(&mirror, &Panel::draftChanged);
        click("allStreams");
        choose("presets", 2);
        click("doneStreams");
        CHECK(mutations.count() == 1 && mirror.dirty());
        CHECK(item("totalBitrate")->property("text") == "180 Mbps total");
        for (const auto& row : mirror.draft()["monitors"].toList()) {
            CHECK(row.toMap()["fps"] == 120 && row.toMap()["bitrate"] == 60000000);
        }
        CHECK(mirror.draft()["macbook"] == stable["macbook"]);
        click("allStreams");
        choose("all_yuv444", 1);
        click("doneStreams");
        click("display2");
        choose("hidpi", 1);
        CHECK(item("liveFormat0")->property("text").toString().contains("4:2:0"));
        CHECK(item("yuv444")->property("displayText") == "4:4:4");
        CHECK(item("hidpi")->property("displayText") == "HiDPI 2×");
        shot("remoteColor");
        click("allStreams");
        CHECK(item("all_hidpi")->property("displayText") == "Mixed");
        click("matchSelected");
        click("doneStreams");
        for (const auto& entry : mirror.draft()["monitors"].toList()) CHECK(entry.toMap()["hidpi"].toBool());
        click("display1");
        shot("remoteEditor");
        mirror.setLiveFormats({});
        CHECK(!item("liveFormat0")->isVisible());
        click("discardButton");
        CHECK(mirror.draft() == stable && !mirror.dirty());
        // Simulate hot-plug on the PC and the JSON round trip to the Mac.
        using namespace wd::ui::monitor;
        auto profile = packet["config"].toMap();
        const auto initialScreens = packet["screens"].toList();
        adapt(profile, initialScreens);
        const auto originalRows = profile["monitors"].toList();
        auto screens = initialScreens;
        for (int count : {1, 2, 4, 8, 16, wd::maxDisplayTracks, 3, 4}) {
            screens = initialScreens.mid(0, count);
            while (screens.size() < count) {
                auto extra = initialScreens.last().toMap();
                const auto name = QString("Aux%1").arg(screens.size()+1);
                extra["name"] = extra["label"] = extra["serial"] = name;
                extra["primary"] = false;
                screens.append(extra);
            }
            adapt(profile, screens);
            const auto rows = profile["monitors"].toList();
            CHECK(rows.size() == count && validRows(rows) && fits(rows, profile["macbook"].toMap()));
            if (count == 3) CHECK(rows == originalRows);
            auto snapshot = packet;
            snapshot["screens"] = screens;
            snapshot["config"] = wd::ui::media::publicConfig(profile, profile["macbook"].toMap());
            snapshot["brightness"] = QVariantMap{};
            CHECK(wd::ui::media::validSnapshot(wireCopy(snapshot)));
            if (count <= 4) {
                CHECK(mirror.loadRemote(wireCopy(snapshot), true));
                CHECK(mirror.macIndex() == count && mirror.centerIndex() == roleIndex(rows, "center"));
            }
        }
        click("display3");
        CHECK(w->property("activeMonitor").toInt() == 3);
        choose("bitrate", 5);
        CHECK(mirror.draft()["monitors"].toList()[3].toMap()["bitrate"] == 60000000);
        CHECK(mirror.dirty() && !mirror.loadRemote(packet));
        shot("remoteFour");
        mirror.discard();
        CHECK(mirror.loadRemote(packet, true) && mirror.draft() == stable);
        CHECK(w->property("activeMonitor").toInt() == mirror.centerIndex());
        click("tab1");
        CHECK(!item("host")->isVisible() && !item("forget")->isVisible());
        CHECK(item("codec")->isVisible() && item("volume")->isVisible());
        mirror.change("codec", 2);
        mirror.change("volume", 0.63);
        mirror.edit(0, "yuv444", true);
        mirror.edit(1, "hidpi", true);
        mirror.preset(3);
        mirror.moveMonitor(3, 80, 1080, 0);
        CHECK(mirror.apply() && requests.count() == 2);
        CHECK(pc.applyRemote(wireCopy(requests[1][0].toMap()), error));
        CHECK(pc.settings()["volume"] == 0.63 && pc.settings()["codec"] == 2);
        CHECK(pc.settings()["macbook"].toMap()["x"] == 80 && pc.presetIndex() == 3);
        CHECK(pc.settings()["monitors"].toList()[0].toMap()["yuv444"].toBool());
        CHECK(mirror.loadRemote(wireCopy(pc.remoteSnapshot()), true));
        CHECK(!mirror.dirty() && changed.isEmpty() && localApply.isEmpty());
        shot("remoteAudio");
        click("tab0");
        const auto normal=mirror.draft()["monitors"].toList();
        CHECK(mirror.saveWorkspace("Mac",1));
        mutations.clear();
        choose("sourcePresets",2);
        CHECK(mutations.count() == 1);
        CHECK(mirror.draft()["monitors"].toList()[1].toMap()["source"]=="windows");
        CHECK(!mirror.saveWorkspace("Duplicate key",1));
        CHECK(mirror.saveWorkspace("Play",2));
        CHECK(mirror.loadWorkspace("Mac"));
        CHECK(mirror.draft()["monitors"].toList()==normal);
        CHECK(mirror.loadWorkspace("Play"));
        mirror.edit(1,"suspend",true);
        mirror.edit(1,"macInput",true);
        mirror.setRates(-1,60,30);
        const auto changedRows=mirror.draft()["monitors"].toList();
        CHECK(changedRows[1].toMap()["fps"]==normal[1].toMap()["fps"]);
        CHECK(changedRows[1].toMap()["rotation"]==normal[1].toMap()["rotation"]);
        CHECK(changedRows[1].toMap()["suspend"].toBool());
        shot("workspace");
        mirror.discard();
        click("tab1");
        shot("macGeneral");
        click("tab2");
        shot("macInput");
        mirror.change("dark",false);
        shot("macInputLight");
        CHECK(!mirror.dirty());
        mirror.change("dark",true);
        CHECK(mirror.loadWorkspace("Play"));
        w->resize(740,510);
        shot("compactInput");
        click("tab0");
        shot("compactWorkspace");
        mirror.setIssues({{"center","Windows is unavailable"}});
        QTest::qWait(70);
        CHECK(item("retryOutputs")->isVisible());
        CHECK(item("connectButton")->mapToScene(item("connectButton")->boundingRect().topRight()).x() <= w->width());
        for (int i = 0; i < 4; ++i) {
            auto* tab = item(QString("tab%1").arg(i));
            auto* label = tab->property("contentItem").value<QQuickItem*>();
            CHECK(label && !label->property("truncated").toBool());
        }
        shot("compactError");
        mirror.setIssues({});
        click("tab2");
        w->resize(1180,850);
        QTest::qWait(70);
        CHECK(mirror.controls()["macClipboard"] == 1 && mirror.controls()["languageKey"] == 3);
        CHECK(mirror.controls()["scrollSpeed"] == 100 && mirror.controls()["scrollAcceleration"] == 20);
        CHECK(mirror.controls()["sideEdges"] == 1);
        const auto displayDraft=mirror.draft();
        const bool displayDirty=mirror.dirty();
        click("sideEdges");
        CHECK(mirror.controls()["sideEdges"] == 0 && mirror.dirty()==displayDirty && mirror.draft()==displayDraft);
        click("macClipboard");
        choose("languageKey", 1);
        choose("scrollMode",1);
        CHECK(!mirror.controls()["precisionScroll"].toBool() && !mirror.controls()["scrollSteps"].toBool());
        choose("scrollMode",2);
        CHECK(mirror.controls()["bringWindow"]==1 && mirror.controls()["openHere"]==1);
        mirror.setControl("openHere",0);
        mirror.setControl("bringWindow",0);
        CHECK(mirror.dirty()==displayDirty && mirror.draft()==displayDraft);
        item("scrollSpeed")->forceActiveFocus();
        QTest::keyClick(w, Qt::Key_Right);
        item("scrollAcceleration")->forceActiveFocus();
        QTest::keyClick(w, Qt::Key_Left);
        CHECK(mirror.controls()["macClipboard"] == 0 && mirror.controls()["languageKey"] == 1);
        CHECK(mirror.controls()["scrollSpeed"] == 101 && mirror.controls()["scrollAcceleration"] == 19);
        CHECK(mirror.controls()["scrollSteps"] == 1);
        const auto controls = mirror.controls();
        mirror.setControl("scrollSpeed", 24);
        mirror.setControl("scrollAcceleration", 101);
        mirror.setControl("scrollSteps", 2);
        mirror.setControl("languageKey", 4);
        mirror.setControl("macClipboard", -1);
        mirror.setControl("unknown", 1);
        CHECK(mirror.controls() == controls);
        mirror.removeWorkspace("Play");
        CHECK(mirror.workspaces()==QStringList{"Mac"});
        mirror.discard();
        mirror.setStats("PC stats");
        click("tab3");
        CHECK(item("stats")->property("text") == "PC stats");
#ifdef Q_OS_MACOS
        CHECK(mirror.settingsWindow() == w);
        QTest::keySequence(w, QKeySequence::Close);
#else
        w->close();
#endif
        QTest::qWait(30);
        CHECK(!w->isVisible() && stop.count() == 1);
    }
    // The Mac only persists explicit workspace presets. Never duplicate the PC profile or host credentials.
    const auto files=QDir(mirrorPreferences.filePath("WirelessDock")).entryList(QDir::Files);
    CHECK(files==QStringList{"Workspaces.ini"});
    QFile saved(mirrorPreferences.filePath("WirelessDock/Workspaces.ini"));
    CHECK(saved.open(QIODevice::ReadOnly));
    const auto body=saved.readAll();
    CHECK(!body.contains("pc-private.invalid") && !body.contains("hotkeys") && !body.contains("trusted"));
    Panel restored(nullptr,true);
    CHECK(restored.controls()["macClipboard"] == 0 && restored.controls()["languageKey"] == 1);
    CHECK(restored.controls()["scrollSpeed"] == 101 && restored.controls()["scrollAcceleration"] == 19);
    CHECK(restored.controls()["scrollSteps"] == 1);
    CHECK(restored.controls()["precisionScroll"] == 0);
    CHECK(restored.controls()["openHere"] == 0 && restored.controls()["bringWindow"] == 0);
    CHECK(restored.controls()["sideEdges"] == 0);
    CHECK(restored.workspaces()==QStringList{"Mac"} && restored.workspaceShortcut("Mac")==1);
    return 0;
}

int main(int argc, char** argv) {
    // Must run in isolation even when invoked outside CTest.
    QTemporaryDir preferences;
    CHECK(preferences.isValid());
    const bool three = argc > 1 && QByteArray(argv[1]) == "--multidisplay";
    const auto workingDirectory=QDir::currentPath();
    if (three) {
        QFile screens(preferences.filePath("screens.json"));
        CHECK(screens.open(QIODevice::WriteOnly));
        screens.write(R"({"screens":[
          {"name":"Center","x":0,"y":0,"width":1920,"height":1080},
          {"name":"Left","x":-1920,"y":0,"width":1920,"height":1080},
          {"name":"Right","x":1920,"y":0,"width":1080,"height":1920}
        ]})");
        screens.close();
        // Qt splits platform options on ':', including a Windows drive letter.
        // Load the fixture relative to its private directory on every platform.
        CHECK(QDir::setCurrent(preferences.path()));
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=screens.json");
    } else qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QUICK_BACKEND", "software");
#ifdef Q_OS_WIN
    // The offscreen platform uses Qt's font directory instead of DirectWrite.
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR"))
        qputenv("QT_QPA_FONTDIR", qgetenv("WINDIR") + "/Fonts");
#endif
    QApplication app(argc, argv);
    CHECK(QDir::setCurrent(workingDirectory));
    if (three && QGuiApplication::screens().size() != 3) {
        qInfo("This Qt offscreen plugin does not accept a multi-screen configuration.");
        return 77;
    }
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());
    {
        wd::ui::Panel panel;
        panel.show();
        QTest::qWait(200);
        auto* w = qobject_cast<QQuickWindow*>(QGuiApplication::focusWindow());
        CHECK(w != nullptr);
        auto item = [w](const QString& name) { return findItem(w->contentItem(), name); };
        auto center = [&item](const QString& name) {
            auto* control = item(name);
            if (!control) qFatal("Missing visual control %s", qPrintable(name));
            return control->mapToScene(control->boundingRect().center()).toPoint();
        };
        auto click = [&](const QString& name) {
            QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, center(name));
            QTest::qWait(40);
        };
        auto choose = [&](const QString& name, int row) {
            click(name);
            QTest::keyClick(w, Qt::Key_Home);
            for (int n = 0; n < row; ++n) QTest::keyClick(w, Qt::Key_Down);
            QTest::keyClick(w, Qt::Key_Return);
            QTest::qWait(70);
        };
        auto screenshot = [w](const QString& name) {
            QTest::qWait(200);
            const auto image = w->grabWindow();
            if (image.isNull()) qFatal("No render");
            if (qEnvironmentVariableIsSet("WD_UI_SCREENSHOTS")) image.save(name + ".png");
        };
        auto monitor = [&panel](int i) { return panel.draft()["monitors"].toList()[i].toMap(); };
        w->resize(1100,850);
        screenshot(three ? "three" : "main");
        if (three) {
            CHECK(monitor(0)["screen"] == "Left" && monitor(0)["enabled"].toBool());
            CHECK(monitor(1)["screen"] == "Center");
            CHECK(monitor(2)["screen"] == "Right" && monitor(2)["enabled"].toBool());
            CHECK(panel.presetIndex() == 2);
            CHECK(panel.displays()[2].toMap()["orientation"] == 90);
            CHECK(monitor(2)["rotation"] == 90 && monitor(2)["width"] == 1080 && monitor(2)["height"] == 1920);
            CHECK(panel.draftValidation().isEmpty());
            click("display2");
            click("width");
            QTest::keyClick(w, Qt::Key_A, Qt::ControlModifier);
            for (auto key : {Qt::Key_1, Qt::Key_2, Qt::Key_0, Qt::Key_0}) QTest::keyClick(w,key);
            click("display1");
            CHECK(monitor(2)["width"] == 1200 && monitor(1)["width"] == 1920);
            panel.discard();
            panel.edit(0, "screen", "Right");
            CHECK(monitor(2)["screen"] == "Right" && !panel.draftValidation().isEmpty());
            panel.edit(2, "screen", "Right");
            CHECK(!panel.draftValidation().isEmpty());
            panel.edit(2, "screen", "Left");
            CHECK(panel.draftValidation().isEmpty());
            panel.resetLayout();
            CHECK(monitor(2)["screen"] == "Left");
            click("autoMap");
            CHECK(monitor(0)["screen"] == "Left" && monitor(2)["screen"] == "Right");
            CHECK(monitor(2)["rotation"] == 90 && monitor(2)["autoScreen"].toBool());
            panel.moveMonitor(2, 0, 0, 0);
            CHECK(!panel.draftValidation().isEmpty());
            panel.resetLayout();
            click("display2");
            click("enabled");
            CHECK(!monitor(2)["enabled"].toBool() && panel.draftValidation().isEmpty());
            const auto priorRate = monitor(2)["bitrate"];
            panel.setRates(-1,120,60);
            CHECK(monitor(2)["bitrate"] == priorRate && monitor(0)["bitrate"] == 60000000);
            click("enabled");
            CHECK(monitor(2)["enabled"].toBool());
            panel.discard();
            const auto startPoint = center("display0");
            QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, startPoint);
            for (int dy = 1; dy <= 40; ++dy)
                QTest::mouseMove(w, startPoint + QPoint(0, dy), 2);
            QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, startPoint + QPoint(0,40));
            QTest::qWait(100);
            CHECK(w->property("activeMonitor").toInt() == 0);
            CHECK(monitor(0)["y"].toInt() > 0);
            panel.moveMonitor(0, -1923, 10, 12);
            CHECK(monitor(0)["x"] == -1920 && monitor(0)["y"] == 0);
            panel.moveMonitor(1, 120, 110, 0);
            panel.edit(1, "enabled", false);
            CHECK(monitor(1)["x"] == 0 && monitor(1)["enabled"].toBool());
            CHECK(monitor(0)["x"] == -2040 && monitor(2)["x"] == 1800);
            panel.resetLayout();
            panel.edit(0, "width", 1925);
            CHECK(monitor(0)["width"] == 1924);
            panel.resetLayout();
            CHECK(monitor(0)["width"] == 1920);

            click("display1");
            panel.preset(2);
            CHECK(monitor(1)["fps"] == 90);
            screenshot("three90");
            choose("fps", 8);
            CHECK(item("customRateValue")->hasActiveFocus());
            QTest::keyClick(w, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(w, Qt::Key_8);
            QTest::keyClick(w, Qt::Key_5);
            QTest::keyClick(w, Qt::Key_Return);
            QTest::qWait(60);
            CHECK(item("applyButton")->isEnabled());
            click("applyButton");
            CHECK(panel.settings()["monitors"].toList()[1].toMap()["fps"] == 85);
            panel.preset(2);
            CHECK(panel.apply());
            CHECK(panel.settings()["macbook"].toMap()["x"] == 204);
            CHECK(panel.settings()["macbook"].toMap()["y"] == 1080);
            QSignalSpy applied(&panel, &wd::ui::Panel::applyRequested);
            QSignalSpy changed(&panel, &wd::ui::Panel::settingsChanged);
            QSignalSpy dimmer(&panel, &wd::ui::Panel::brightnessRequested);
            const auto priorSettings = panel.settings();
            auto* slider = item("brightnessSlider");
            CHECK(slider && !slider->isVisible());
            panel.setBrightness("center", 37);
            CHECK(panel.brightness().isEmpty());
            panel.setConnected(true);
            panel.show();
            QTest::qWait(100);
            CHECK(!slider->isVisible());
            // Only exercise the panel and inspect signals. No DDC backend is linked here.
            panel.setBrightness("center", 54);
            CHECK(slider->isVisible() && item("brightnessPercent")->property("text") == "54%");
            screenshot("brightness");
            CHECK(!panel.dirty());
            auto chooseRate = [&](int row) {
                click("allStreams");
                choose("presets", row+8);
                click("doneStreams");
            };
            const auto beforeRate=panel.settings();
            panel.preset(4);
            panel.edit(1,"yuv444",true);
            panel.edit(2,"hidpi",true);
            for(int i:{0,2,3,1}){
                chooseRate(i);
                CHECK(panel.bitrateIndex()==i);
                CHECK(monitor(0)["bitrate"].toInt()==(30+i*15)*1000000);
                CHECK(monitor(1)["bitrate"].toInt()==(30+i*15)*2000000);
                CHECK(monitor(2)["bitrate"]==monitor(0)["bitrate"]);
                CHECK(panel.presetIndex()==4 && panel.draft()["codec"]==2);
                CHECK(monitor(1)["yuv444"].toBool() && monitor(2)["hidpi"].toBool());
                CHECK(monitor(2)["rotation"]==90 && monitor(2)["screen"]=="Right");
                CHECK(!panel.bitrateOnly() && panel.settings()==beforeRate && !dimmer.count());
            }
            panel.discard();
            CHECK(panel.bitrateIndex()==4 && !panel.dirty());
            chooseRate(1);
            CHECK(panel.bitrateOnly() && panel.presetIndex()==2 && !changed.count());
            CHECK(panel.brightness()["center"]==54);
            screenshot("bitrate");
            choose("bitrate", 12);
            CHECK(item("customRateValue")->hasActiveFocus());
            QTest::keyClick(w,Qt::Key_A,Qt::ControlModifier);
            QTest::keyClick(w,Qt::Key_8);
            QTest::keyClick(w,Qt::Key_7);
            QTest::keyClick(w,Qt::Key_Return);
            QTest::qWait(50);
            CHECK(monitor(1)["bitrate"]==87000000 && panel.bitrateIndex()==4);
            CHECK(panel.bitrateOnly() && beforeRate==panel.settings());
            click("allStreams");
            CHECK(item("all_bitrate")->property("displayText") == "Mixed");
            choose("all_fps", 4);
            CHECK(monitor(1)["bitrate"] == 87000000 && monitor(0)["bitrate"] == 45000000);
            choose("all_bitrate", 5);
            click("doneStreams");
            for (int i : {0, 1, 2}) CHECK(monitor(i)["bitrate"] == 60000000 && monitor(i)["fps"] == 120);
            CHECK(item("totalBitrate")->property("text") == "180 Mbps total");
            CHECK(monitor(2)["rotation"] == 90 && monitor(2)["screen"] == "Right");
            panel.discard();
            CHECK(!panel.dirty() && !panel.bitrateOnly());
            const auto startSlider = center("brightnessSlider");
            QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, startSlider);
            for (int dx = 1; dx <= 35; ++dx)
                QTest::mouseMove(w, startSlider + QPoint(dx,0), 2);
            CHECK(dimmer.count() >= 1 && dimmer.count() < 5);
            const int preview = slider->property("amount").toInt();
            CHECK(preview > 54 && item("brightnessPercent")->property("text") == QString::number(preview) + "%");
            QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, startSlider + QPoint(35,0));
            QTest::qWait(50);
            CHECK(dimmer.last()[0] == "center" && dimmer.last()[1].toInt() == preview);
            CHECK(item("brightnessPercent")->property("text") == QString::number(preview) + "%");
            panel.setBrightness("center", preview);
            dimmer.clear();
            panel.setBrightness("center", 72);
            CHECK(item("brightnessPercent")->property("text") == "72%");
            slider->forceActiveFocus();
            QTest::keyClick(w, Qt::Key_Right);
            CHECK(dimmer.count() == 1 && dimmer[0][0] == "center" && dimmer[0][1] == 73);
            panel.setBrightness("right", 0);
            click("display2");
            CHECK(slider->isVisible() && item("brightnessPercent")->property("text") == "0%");
            panel.setBrightness("right", 100);
            CHECK(item("brightnessPercent")->property("text") == "100%");
            w->resize(740,620);
            screenshot("brightnessSmall");
            w->resize(1100,850);
            QTest::qWait(60);
            panel.edit(2, "screen", "Left");
            CHECK(!slider->isVisible());
            panel.requestBrightness("right", 45);
            CHECK(dimmer.count() == 1);
            panel.discard();
            CHECK(slider->isVisible());
            panel.setBrightness("right", -1);
            CHECK(!slider->isVisible());
            click("display3");
            CHECK(!slider->isVisible());
            click("display1");
            CHECK(slider->isVisible());
            panel.clearBrightness();
            CHECK(!slider->isVisible());
            panel.setBrightness("center", 61);
            panel.setConnected(false);
            panel.setBrightness("center", 62);
            CHECK(!slider->isVisible() && panel.brightness().isEmpty());
            panel.setConnected(true);
            panel.show();
            QTest::qWait(70);
            CHECK(!slider->isVisible());
            CHECK(changed.count() == 0 && applied.count() == 0 && !panel.dirty());
            CHECK(panel.settings() == priorSettings);
            CHECK(monitor(2)["rotation"] == 90);
            click("display2");
            choose("rotation", 2);
            CHECK(panel.dirty());
            CHECK(monitor(2)["rotation"] == 180 && monitor(2)["width"] == 1920 && monitor(2)["height"] == 1080);
            CHECK(panel.settings()["monitors"].toList()[2].toMap()["rotation"] == 90);
            CHECK(changed.count() == 0 && applied.count() == 0);
            choose("rotation", 3);
            CHECK(monitor(2)["rotation"] == 270 && monitor(2)["width"] == 1080);
            choose("rotation", 0);
            CHECK(monitor(2)["rotation"] == 0 && monitor(2)["width"] == 1920);
            click("discardButton");
            CHECK(!panel.dirty() && monitor(2)["rotation"] == 90);
            click("display0");
            choose("rotation", 3);
            CHECK(monitor(0)["rotation"] == 270 && monitor(0)["x"] == -1080);
            CHECK(panel.draftValidation().isEmpty());
            click("discardButton");
            click("display1");
            choose("rotation", 1);
            CHECK(monitor(1)["width"] == 1080 && monitor(2)["x"] == 1080);
            CHECK(panel.draft()["macbook"].toMap()["y"] == 1920);
            CHECK(panel.draftValidation().isEmpty());
            click("discardButton");
            panel.setMacSize(1728,1117);
            CHECK(!panel.dirty() && panel.draft()["macbook"].toMap()["x"] == 96);
            panel.setMacSize(0,0);
            CHECK(!panel.draft()["macbook"].toMap()["enabled"].toBool());
            panel.setMacSize(1512,982);
            CHECK(panel.draft()["macbook"].toMap()["enabled"].toBool());
            const auto startMac = center("display3");
            QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, startMac);
            for (int dx = 1; dx <= 52; ++dx)
                QTest::mouseMove(w, startMac - QPoint(dx,0), 2);
            CHECK(item("guideY")->isVisible());
            QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, startMac - QPoint(52,0));
            QTest::qWait(100);
            CHECK(w->property("activeMonitor").toInt() == 3);
            CHECK(panel.draft()["macbook"].toMap()["x"].toInt() < 204);
            CHECK(panel.draft()["macbook"].toMap()["y"] == 1080);
            CHECK(changed.count() == 0 && applied.count() == 0);
            CHECK(panel.draftValidation().isEmpty());
            screenshot("macMoved");
            click("applyButton");
            CHECK(!panel.dirty() && changed.count() == 1 && applied.count() == 1);
            CHECK(panel.settings()["macbook"].toMap()["x"].toInt() < 204);
            panel.moveMonitor(3, 0, 0, 0);
            CHECK(!panel.draftValidation().isEmpty() && !panel.apply());
            CHECK(!item("applyButton")->isEnabled());
            CHECK(changed.count() == 1 && applied.count() == 1);
            panel.discard();
            panel.moveMonitor(3, 204, 1500, 0);
            CHECK(!panel.draftValidation().isEmpty());
            panel.resetLayout();
            panel.setConnected(false);
            click("display2");
            panel.preset(3);
            CHECK(monitor(2)["fps"] == 120);
            click("applyButton");
            CHECK(changed.count() == 2 && applied.count() == 2);
            screenshot("three120");
            const auto prior = panel.settings();
            auto selectMode = [&](int role, int mode) {
                click(QString("display%1").arg(role));
                choose("yuv444", mode & 1);
                choose("hidpi", mode >> 1);
            };
            for (int i : {0, 1, 2}) {
                CHECK(monitor(i)["yuv444"].typeId() == QMetaType::Bool && !monitor(i)["yuv444"].toBool());
                CHECK(monitor(i)["hidpi"].typeId() == QMetaType::Bool && !monitor(i)["hidpi"].toBool());
            }
            selectMode(2, 3);
            CHECK(monitor(2)["yuv444"].toBool() && monitor(2)["hidpi"].toBool());
            CHECK(!monitor(0)["yuv444"].toBool() && !monitor(1)["hidpi"].toBool());
            CHECK(monitor(2)["width"] == 1080 && monitor(2)["height"] == 1920 && monitor(2)["rotation"] == 90);
            CHECK(panel.draftValidation().isEmpty() && panel.draft()["codec"] == 0);
            screenshot("textQuality");
            click("display0");
            CHECK(item("yuv444")->property("currentIndex") == 0);
            selectMode(0, 1);
            CHECK(monitor(0)["yuv444"].toBool() && !monitor(0)["hidpi"].toBool());
            click("display1");
            selectMode(1, 2);
            CHECK(!monitor(1)["yuv444"].toBool() && monitor(1)["hidpi"].toBool());
            click("display3");
            CHECK(!item("rotation")->isVisible() && !item("yuv444")->isVisible());
            click("display2");
            CHECK(item("yuv444")->property("currentIndex") == 1 && item("hidpi")->property("currentIndex") == 1);
            for (int codec : {1, 3}) {
                panel.change("codec", codec);
                CHECK(!item("applyButton")->isEnabled());
                CHECK(panel.draftValidation().contains("HEVC") && !panel.apply());
            }
            CHECK(panel.settings() == prior && changed.count() == 2 && applied.count() == 2);
            click("discardButton");
            CHECK(!panel.dirty() && panel.draft() == prior);
            panel.change("codec", 2);
            selectMode(2, 3);
            CHECK(panel.draftValidation().isEmpty());
            click("applyButton");
            CHECK(panel.settings()["monitors"].toList()[2].toMap()["hidpi"].toBool());
            CHECK(panel.settings()["monitors"].toList()[2].toMap()["yuv444"].toBool());
            CHECK(changed.count() == 3 && applied.count() == 3);
            panel.change("dark", false);
            panel.change("language", "en");
            CHECK(panel.apply());
            screenshot("threeLight");
            w->hide();
            return remoteTests();
        }
        CHECK(panel.draft()["port"] == 49829);
        CHECK(!panel.draft()["autoConnect"].toBool());
        CHECK(panel.macIndex() == 1 && panel.centerIndex() == 0);
        CHECK(monitor(0)["role"] == "center" && monitor(0)["enabled"].toBool());
        CHECK(item("display0") && item("display1") && !item("display2"));
        CHECK(panel.draftValidation().isEmpty());
        QSignalSpy start(&panel, &wd::ui::Panel::connectRequested);
        QSignalSpy stop(&panel, &wd::ui::Panel::disconnectRequested);
        click("connectButton");
        CHECK(start.count() == 1);
        panel.setBusy(true);
        panel.setPin("1234");
        click("connectButton");
        CHECK(stop.count() == 1);
        panel.setBusy(false);
        CHECK(panel.pin().isEmpty());
        QTest::qWait(50);

        click("display0");
        CHECK(!item("enabled")->isVisible());
        panel.edit(0, "enabled", false);
        CHECK(monitor(0)["enabled"].toBool());
        panel.edit(0, "width", 1925);
        CHECK(monitor(0)["width"] == 1924);
        panel.resetLayout();
        const auto beforeDisabled = panel.draft();
        panel.setRates(1,120,60);
        panel.setRates(-2,120,60);
        panel.setRates(-1,120,201);
        panel.setRates(-1,23,60);
        panel.setFormat(-1,"screen",true);
        CHECK(panel.draft() == beforeDisabled);
        choose("fps", 3);
        CHECK(monitor(0)["fps"] == 90);
        click("allStreams");
        choose("presets", 2);
        click("doneStreams");
        CHECK(monitor(0)["fps"] == 120 && monitor(0)["bitrate"] == 60000000);
        panel.preset(4);
        CHECK(monitor(0)["fps"] == 240 && panel.draft()["codec"] == 2);
        panel.change("localCursor", true);
        panel.change("relative", true);
        CHECK(!panel.draft()["localCursor"].toBool());
        panel.change("relative", false);
        CHECK(panel.draft()["localCursor"].toBool());
        panel.change("localCursor", false);
        screenshot("fast");
        panel.change("codec", 0);
        panel.preset(1);
        CHECK(panel.presetIndex() == 1);
        CHECK(!panel.setShortcut(0, Qt::Key_A, 0));
        CHECK(!panel.setShortcut(1, Qt::Key_F12, Qt::ControlModifier | Qt::AltModifier));
        CHECK(panel.setShortcut(1, Qt::Key_F6, Qt::ControlModifier));
        panel.remap(91, 162);

        for (int i = 1; i < 4; ++i) {
            click(QString("tab%1").arg(i));
            CHECK(w->property("page").toInt() == i);
            screenshot(QString("page%1").arg(i));
        }
        panel.setStats("stats from client");
        CHECK(item("stats")->property("text").toString() == "stats from client");
        click("tab0");
        panel.change("dark", false);
        panel.change("language", "en");
        CHECK(panel.saveAs("Work"));
        panel.selectBitrate(1);
        CHECK(!panel.saveAs("Work"));
        panel.change("host", "office.local");
        panel.edit(0, "hidpi", true);
        panel.edit(0, "yuv444", true);
        panel.selectProfile("Home");
        CHECK(panel.draft()["host"].toString().isEmpty());
        panel.selectProfile("Work");
        w->resize(740,620);
        screenshot("light");
        CHECK(w->property("activeMonitor").toInt() == 0);
        CHECK(item("fps")->property("displayText") == "120 FPS");
        CHECK(panel.dirty());
        CHECK(panel.apply());
        panel.setConnected(true);
        CHECK(!w->isVisible());
        panel.showStats();
        CHECK(w->isVisible() && w->property("page").toInt() == 3);
    }
    {
        wd::ui::Panel restored;
        CHECK(restored.profile() == "Work");
        CHECK(restored.bitrateIndex()==1 && restored.presetIndex()==1);
        CHECK(restored.settings()["host"] == "office.local");
        CHECK(restored.settings()["language"] == "en");
        const auto center = restored.settings()["monitors"].toList()[0].toMap();
        CHECK(center["hidpi"].toBool() && center["yuv444"].toBool());
        CHECK(restored.settings()["hotkeys"].toStringList()[1] == "Ctrl+F6");
        CHECK(restored.settings()["remap"].toMap()["91"] == 162);
        CHECK(restored.pin().isEmpty() && restored.stats().isEmpty());
        restored.deleteProfile();
        restored.deleteProfile();
        CHECK(restored.profiles().size() == 1 && restored.profile() == "Home");
    }
    {
        // Legacy single-display profiles predate text quality controls.
        QSettings prefs(QSettings::IniFormat, QSettings::UserScope, "WirelessDock", "DockPanel");
        auto data = QJsonDocument::fromJson(prefs.value("v1").toByteArray()).toVariant().toMap();
        auto profiles = data["profiles"].toMap();
        auto work = profiles["Work"].toMap();
        work.remove("macbook");
        auto rows = work["monitors"].toList();
        for (auto& row : rows) {
            auto m = row.toMap();
            m.remove("yuv444");
            m.remove("hidpi");
            m.remove("rotation");
            row = m;
        }
        work["monitors"] = rows;
        profiles["Work"] = work;
        data["profiles"] = profiles;
        prefs.setValue("v1", QJsonDocument::fromVariant(data).toJson(QJsonDocument::Compact));
        prefs.sync();
        wd::ui::Panel migrated;
        const auto config = migrated.settings();
        CHECK(config["monitors"].toList().size() == 1);
        CHECK(config["monitors"].toList().first().toMap()["rotation"] == 0);
        CHECK(config["macbook"].toMap()["x"] == 204);
        CHECK(config["host"] == "office.local" && !migrated.dirty());
        for (const auto& monitor : config["monitors"].toList()) {
            const auto m = monitor.toMap();
            CHECK(m["yuv444"].typeId() == QMetaType::Bool && !m["yuv444"].toBool());
            CHECK(m["hidpi"].typeId() == QMetaType::Bool && !m["hidpi"].toBool());
        }
    }
    return 0;
}
