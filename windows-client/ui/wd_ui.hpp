// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QObject>
#include <QVariantMap>
#include <memory>

class QWindow;
class QMenu;

namespace wd::ui {

// Local setup and remote editing each get a window. A background PC has only a tray icon.
// Construct on the QApplication thread. No secrets go into settings().
class Panel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList workspaces READ workspaces NOTIFY draftChanged)
    Q_PROPERTY(QString workspace READ workspace NOTIFY draftChanged)
    Q_PROPERTY(QVariantMap controls READ controls NOTIFY controlsChanged)
    Q_PROPERTY(bool remote READ remote CONSTANT)
    Q_PROPERTY(bool remoteAvailable READ remoteAvailable NOTIFY stateChanged)
    Q_PROPERTY(bool remoteLoaded READ remoteLoaded NOTIFY stateChanged)
    Q_PROPERTY(bool canQueueConnection READ canQueueConnection NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap config READ draft NOTIFY draftChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY draftChanged)
    Q_PROPERTY(QStringList editedRoles READ editedRoles NOTIFY draftChanged)
    Q_PROPERTY(int centerIndex READ centerIndex NOTIFY draftChanged)
    Q_PROPERTY(int macIndex READ macIndex NOTIFY draftChanged)
    Q_PROPERTY(QString draftValidation READ draftValidation NOTIFY draftChanged)
    Q_PROPERTY(QVariantList displays READ displays NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList outputs READ outputs NOTIFY devicesChanged)
    Q_PROPERTY(QStringList profiles READ profiles NOTIFY draftChanged)
    Q_PROPERTY(int presetIndex READ presetIndex NOTIFY draftChanged)
    Q_PROPERTY(int bitrateIndex READ bitrateIndex NOTIFY draftChanged)
    Q_PROPERTY(bool bitrateOnly READ bitrateOnly NOTIFY draftChanged)
    Q_PROPERTY(QString profile READ profile NOTIFY draftChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(QString pin READ pin NOTIFY stateChanged)
    Q_PROPERTY(QString stats READ stats NOTIFY statsChanged)
    Q_PROPERTY(QString validation READ validation NOTIFY validationChanged)
    Q_PROPERTY(QVariantMap brightness READ brightness NOTIFY brightnessChanged)
    Q_PROPERTY(QVariantMap brightnessPreview READ brightnessPreview NOTIFY brightnessPreviewChanged)
    Q_PROPERTY(QVariantMap liveFormats READ liveFormats NOTIFY liveFormatsChanged)
    Q_PROPERTY(QVariantMap issues READ issues NOTIFY stateChanged)
    Q_PROPERTY(bool desktopLocked READ desktopLocked NOTIFY stateChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool hasTray READ hasTray CONSTANT)
public:
    explicit Panel(QObject* parent = nullptr, bool remote = false, bool background = false);
    ~Panel() override;
    // Only the active PC profile's display, video and audio settings can cross
    // this boundary. Remote editors wait for an acknowledged snapshot to save.
    QStringList workspaces() const;
    QString workspace() const;
    QVariantMap controls() const;
    Q_INVOKABLE bool saveWorkspace(QString name, int shortcut);
    Q_INVOKABLE void removeWorkspace(QString name);
    Q_INVOKABLE bool loadWorkspace(QString name);
    Q_INVOKABLE void setControl(QString key, int value);
    Q_INVOKABLE int workspaceShortcut(QString name) const;
    Q_INVOKABLE void controlWindows(QString role);
    Q_INVOKABLE void transferClipboard(bool toWindows);
    bool remote() const;
    bool remoteAvailable() const;
    bool remoteLoaded() const;
    bool canQueueConnection() const;
    void setCanQueueConnection(bool enabled);
    void setRemoteAvailable(bool available);
    QVariantMap remoteSnapshot() const;
    bool applyRemote(const QVariantMap& config, QString& error);
    bool loadRemote(const QVariantMap& snapshot, bool replaceDraft = false);
    QWindow* settingsWindow() const;
    void show();
    void showStats();
    void setTrayPeer(QString address);
    void setStatus(QString);
    void setPin(QString);
    void setStats(QString);
    void setLiveFormats(QVariantMap formats);
    QVariantMap liveFormats() const;
    QVariantMap issues() const;
    void setIssues(QVariantMap issues);
    Q_INVOKABLE void retryOutputs();
    bool desktopLocked() const;
    void setDesktopLocked(bool);
    void refreshDisplaysIfChanged();
    void setConnected(bool);
    void setBusy(bool);
    // Session-local DDC/CI readback. A negative percentage removes support.
    void setBrightness(QString role, int percent);
    void clearBrightness();
    QVariantMap brightness() const;
    QVariantMap brightnessPreview() const;
    Q_INVOKABLE void adjustBrightness(QString role, int percent, bool final);
    Q_INVOKABLE void requestBrightness(QString role, int percent);
    // Transport reads the last applied profile. QML edits a separate draft.
    QVariantMap settings() const;
    void setMacSize(int width, int height);
    QVariantMap draft() const;
    bool dirty() const;
    QStringList editedRoles() const;
    int centerIndex() const;
    int macIndex() const;
    QString draftValidation() const;
    Q_INVOKABLE bool apply();
    Q_INVOKABLE void discard();
    Q_INVOKABLE QVariantMap snapMonitor(int index, int x, int y, int tolerance) const;

    QVariantList displays() const;
    QVariantList outputs() const;
    QStringList profiles() const;
    QString profile() const;
    int presetIndex() const;
    int bitrateIndex() const;
    bool bitrateOnly() const;
    Q_INVOKABLE void selectBitrate(int index);
    QString status() const;
    QString pin() const;
    QString stats() const;
    QString validation() const;
    bool connected() const;
    bool busy() const;
    bool hasTray() const;
    void addUpdatesMenu(QMenu* menu);

    Q_INVOKABLE void change(const QString& key, const QVariant& value);
    // target -1 = enabled external displays. Zero leaves a field untouched.
    Q_INVOKABLE void setRates(int target, int fps, int mbps);
    Q_INVOKABLE void setSourcePreset(int index);
    Q_INVOKABLE void copyStreamSettings(const QString& role);
    Q_INVOKABLE void setFormat(int target, const QString& key, bool value);
    Q_INVOKABLE void edit(int index, const QString& key, const QVariant& value);
    Q_INVOKABLE void moveMonitor(int index, int x, int y, int snap);
    Q_INVOKABLE void preset(int index);
    Q_INVOKABLE void resetLayout();
    Q_INVOKABLE void resetMapping();
    Q_INVOKABLE bool saveAs(const QString& name);
    Q_INVOKABLE void selectProfile(const QString& name);
    Q_INVOKABLE void deleteProfile();
    Q_INVOKABLE bool setShortcut(int index, int key, int modifiers);
    Q_INVOKABLE void remap(int from, int to);
    Q_INVOKABLE void toggle();

Q_SIGNALS:
    void controlsChanged();
    void workspacePermissionChanged();
    void workspacesChanged();
    void windowsRequested(QString role);
    void clipboardRequested(bool toWindows);
    void remoteApplyRequested(QVariantMap config);
    void remoteReloadRequested();
    void brightnessRequested(QString role, int percent);
    void brightnessChanged();
    void brightnessPreviewChanged();
    void liveFormatsChanged();
    void connectRequested();
    void retryRequested();
    void disconnectRequested();
    void restartRequested();
    void forgetRequested();
    void settingsChanged();
    void draftChanged();
    void applyRequested();
    void devicesChanged();
    void stateChanged();
    void statsChanged();
    void validationChanged();

private:
    void endBrightnessEdit(const QString& role);
    struct Impl;
    std::unique_ptr<Impl> d;
    bool editing() const;
    void updateDraft();
    void editStreams(int target, const QVariantMap& fields);
    QVariantMap snapshot() const;
    QVariantMap resolveConfig(QVariantMap config) const;
    QString validate(const QVariantMap& config) const;
    void watchScreens();
    void refresh();
    void updateTray();
};

} // namespace wd::ui
