// SPDX-License-Identifier: GPL-3.0-only
#include "ddc.hpp"

#ifdef Q_OS_WIN
#include <windows.h>
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <vector>
#endif

namespace wd::ddc {
#ifdef Q_OS_WIN
namespace {
QString problem(const char* operation, DWORD code = GetLastError()) {
    return QStringLiteral("%1 failed (Windows %2)").arg(QString::fromLatin1(operation)).arg(code);
}

BOOL CALLBACK enumerate(HMONITOR handle, HDC, LPRECT, LPARAM data) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(handle, &info)) return FALSE;
    auto& list = *reinterpret_cast<QList<Binding>*>(data);
    list.append(Binding{QString::fromWCharArray(info.szDevice).toUpper(), reinterpret_cast<quintptr>(handle), {}});
    return TRUE;
}

// One GDI desktop can drive several physical panels in clone mode. Reject
// that case even when a DDC driver exposes just one of the cloned panels.
QString targetPath(const QString& gdi, QString& error, QString* signalMode) {
    constexpr UINT32 flags = QDC_ONLY_ACTIVE_PATHS;
    UINT32 pathCount = 0, modeCount = 0;
    LONG rc = GetDisplayConfigBufferSizes(flags, &pathCount, &modeCount);
    if (rc != ERROR_SUCCESS || !pathCount || !modeCount) {
        error = problem("GetDisplayConfigBufferSizes", rc);
        return {};
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    rc = QueryDisplayConfig(flags, &pathCount, paths.data(), &modeCount, modes.data(), nullptr);
    if (rc != ERROR_SUCCESS) {
        error = problem("QueryDisplayConfig", rc);
        return {};
    }
    QString selected;
    for (UINT32 i = 0; i < pathCount; ++i) {
        const auto& path = paths[i];
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = path.sourceInfo.adapterId;
        source.header.id = path.sourceInfo.id;
        rc = DisplayConfigGetDeviceInfo(&source.header);
        if (rc != ERROR_SUCCESS) {
            error = problem("DisplayConfig source", rc);
            return {};
        }
        if (QString::fromWCharArray(source.viewGdiDeviceName).toUpper() != gdi) continue;
        if (!selected.isEmpty()) {
            error = QStringLiteral("Multiple active targets for the same display");
            return {};
        }
        DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
        target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        target.header.size = sizeof(target);
        target.header.adapterId = path.targetInfo.adapterId;
        target.header.id = path.targetInfo.id;
        rc = DisplayConfigGetDeviceInfo(&target.header);
        if (rc != ERROR_SUCCESS || !target.monitorDevicePath[0] || !path.targetInfo.targetAvailable) {
            error = QStringLiteral("No physical target path for this display");
            return {};
        }
        selected = QString::fromWCharArray(target.monitorDevicePath);
        const auto index = path.targetInfo.modeInfoIdx;
        if (signalMode && index < modeCount && modes[index].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_TARGET) {
            const auto& signal = modes[index].targetMode.targetVideoSignalInfo;
            const auto rate = signal.vSyncFreq;
            if (rate.Denominator && signal.activeSize.cx && signal.activeSize.cy) {
                *signalMode = QString("%1x%2 %3 Hz pixelClock=%4")
                    .arg(signal.activeSize.cx).arg(signal.activeSize.cy)
                    .arg(double(rate.Numerator) / rate.Denominator, 0, 'f', 3)
                    .arg(qulonglong(signal.pixelRate));
            }
        }
    }
    if (selected.isEmpty()) error = QStringLiteral("Display is no longer active");
    return selected;
}

bool matches(Binding& expected, const Token& active, QString& error, QString* signalMode = nullptr) {
    if (!active->load()) {
        error = QStringLiteral("Selection changed");
        return false;
    }
    auto list = monitors(error);
    if (!error.isEmpty()) return false;
    int count = 0;
    for (const auto& screen : list) {
        if (screen.gdi == expected.gdi) {
            if (screen.monitor != expected.monitor) {
                error = QStringLiteral("Display handle changed");
                return false;
            }
            ++count;
        }
    }
    if (count != 1) {
        error = QStringLiteral("Missing or ambiguous display");
        return false;
    }
    const auto path = targetPath(expected.gdi, error, signalMode);
    if (path.isEmpty()) return false;
    if ((!expected.target.isEmpty() && expected.target != path) || !active->load()) {
        error = QStringLiteral("Selected physical display changed");
        return false;
    }
    expected.target = path;
    return true;
}

struct Physical {
    static constexpr BYTE brightness = 0x10;
    PHYSICAL_MONITOR panel{};
    bool direct = false;
    ~Physical() { if (panel.hPhysicalMonitor) DestroyPhysicalMonitor(panel.hPhysicalMonitor); }

    bool open(const Binding& selected, QString& error) {
        auto handle = reinterpret_cast<HMONITOR>(selected.monitor);
        DWORD count = 0;
        if (!GetNumberOfPhysicalMonitorsFromHMONITOR(handle, &count)) {
            error = problem("GetNumberOfPhysicalMonitorsFromHMONITOR");
            return false;
        }
        if (count != 1) {
            error = QStringLiteral("Expected exactly one physical monitor");
            return false;
        }
        if (!GetPhysicalMonitorsFromHMONITOR(handle, 1, &panel)) {
            error = problem("GetPhysicalMonitorsFromHMONITOR");
            return false;
        }
        return true;
    }

    bool supported(QString& error) const {
        DWORD flags = 0, temps = 0;
        if (!GetMonitorCapabilities(panel.hPhysicalMonitor, &flags, &temps)) {
            error = problem("GetMonitorCapabilities (check DDC/CI)");
            return false;
        }
        if (!(flags & MC_CAPS_BRIGHTNESS)) {
            error = QStringLiteral("Monitor does not advertise DDC/CI brightness");
            return false;
        }
        return true;
    }

    bool read(Level& value, QString& error) const {
        DWORD minimum = 0, actual = 0, maximum = 0;
        if (direct) {
            MC_VCP_CODE_TYPE type = MC_MOMENTARY;
            if (!GetVCPFeatureAndVCPFeatureReply(panel.hPhysicalMonitor, brightness, &type, &actual, &maximum)) {
                error = problem("GetVCPFeatureAndVCPFeatureReply (brightness 0x10)");
                return false;
            }
            const Level response{0, quint32(actual), quint32(maximum)};
            if (type != MC_SET_PARAMETER || !response.validVcp()) {
                error = QStringLiteral("Invalid VCP 0x10 reply (type %1, value %2, max %3)")
                            .arg(int(type)).arg(actual).arg(maximum);
                return false;
            }
            value = response;
            return true;
        }
        if (!GetMonitorBrightness(panel.hPhysicalMonitor, &minimum, &actual, &maximum)) {
            error = problem("GetMonitorBrightness");
            return false;
        }
        value = {quint32(minimum), quint32(actual), quint32(maximum)};
        if (value.valid()) return true;
        error = QStringLiteral("Invalid monitor brightness range");
        return false;
    }

    bool prepare(Result& result, bool init, const Token& active) {
        auto& selection = result.binding;
        QString primaryError;
        direct = selection.direct;
        // During key repeat the previous verified reply is the starting
        // point. Avoid immediately polling the same DDC bus twice more.
        if(!init && selection.fresh()){
            result.level={selection.minimum,selection.lastConfirmed,selection.maximum};
            return true;
        }
        if (!direct && ((init && !supported(primaryError)) ||
                        !read(result.level, primaryError))) direct = true;
        if (direct) {
            // Some monitors implement luminance but fail the capabilities
            // string query. Only accept two consecutive, identical replies.
            selection.direct = true;
            Level previous;
            QString issue;
            for (int attempt = 0; attempt < 5; ++attempt) {
                if (attempt || !primaryError.isEmpty()) Sleep(65+attempt*15);
                if (!active->load()) return false;
                Level current;
                if (!read(current, issue)) {
                    previous = {};
                    continue;
                }
                if (previous.validVcp() && previous.current == current.current && previous.high == current.high) {
                    result.level = current;
                    issue.clear();
                    break;
                }
                previous = current;
                issue = QStringLiteral("Unstable VCP 0x10 brightness readings");
            }
            if (!issue.isEmpty()) {
                result.error = primaryError.isEmpty() ? issue : primaryError + QStringLiteral(". ") + issue;
                return false;
            }
        }
        if (!init && (selection.minimum != result.level.low || selection.maximum != result.level.high)) {
            result.error = QStringLiteral("Monitor brightness range changed. Refresh the selection.");
            return false;
        }
        selection.minimum = result.level.low;
        selection.maximum = result.level.high;
        selection.lastRead=std::chrono::steady_clock::now();
        selection.lastConfirmed=result.level.current;
        return true;
    }

    bool write(quint32 value) const {
        return direct ? SetVCPFeature(panel.hPhysicalMonitor, brightness, value)
                      : SetMonitorBrightness(panel.hPhysicalMonitor, value);
    }

    bool verify(const Level& before, quint32 goal, Level& value, QString& error) const {
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (attempt || direct) Sleep(65);
            error.clear();
            if (!read(value, error)) continue;
            if (value.low == before.low && value.high == before.high && value.current == goal) return true;
            error = QStringLiteral("Brightness readback mismatch. Expected %1, received %2")
                        .arg(goal).arg(value.current);
        }
        return false;
    }
};
} // namespace

QList<Binding> monitors(QString& error) {
    error.clear();
    QList<Binding> list;
    if (!EnumDisplayMonitors(nullptr, nullptr, enumerate, reinterpret_cast<LPARAM>(&list))) {
        error = problem("EnumDisplayMonitors");
        return {};
    }
    return list;
}

Result execute(Binding binding, Command command, const Token& active) {
    Result out;
    out.binding = std::move(binding);
    const bool roundtrip = command.action == Action::Roundtrip;
    const bool init = command.action == Action::Read || roundtrip;
    if (!init && out.binding.target.isEmpty()) {
        out.error = QStringLiteral("Brightness support has not been confirmed");
        return out;
    }
    Physical display;
    if (!matches(out.binding, active, out.error, init ? &out.signalMode : nullptr) || !display.open(out.binding, out.error) ||
        !active->load() || !display.prepare(out, init, active)) return out;
    const auto before = out.level;
    out.original = before.current;
    out.requested = before.requested(command.action, command.amount);
    if (out.requested == before.current) {
        out.verified = matches(out.binding, active, out.error);
        return out;
    }
    // The UltraGear DDC bus can reject a write immediately following a read.
    // Wait on the worker, recheck the binding and verify the actual level even
    // if Dxva2 reports an I2C error. Retrying an absolute level is idempotent.
    auto apply=[&](quint32 target,QString& error) {
        for(int attempt=0;attempt<3;++attempt){
            if(display.direct || attempt) Sleep(65+attempt*50);
            error.clear();
            if(!matches(out.binding,active,error)) return false;
            const bool sent=display.write(target);
            const DWORD code=GetLastError();
            if(display.verify(before,target,out.level,error)) return true;
            if(!sent) error=problem(display.direct ? "SetVCPFeature (brightness 0x10)" : "SetMonitorBrightness",code)
                             +QStringLiteral(". ")+error;
            if(out.level.low!=before.low || out.level.high!=before.high) return false;
        }
        return false;
    };
    out.verified=apply(out.requested,out.error);
    if(out.verified){
        out.binding.lastConfirmed=out.level.current;
        out.binding.lastRead=std::chrono::steady_clock::now();
    }

    if (roundtrip) {
        // A failed write may have reached the monitor. Always attempt restoration
        // on this exact handle, but never after a topology/identity change.
        QString failure;
        out.restored=apply(before.current,failure);
        if (!out.restored) out.error = QStringLiteral("RESTORE NOT VERIFIED: ") + failure;
    }
    if (out.error.isEmpty() && !matches(out.binding, active, out.error)) out.verified = false;
    return out;
}

#else
QList<Binding> monitors(QString& error) {
    error = QStringLiteral("DDC/CI is available only on Windows");
    return {};
}
Result execute(Binding binding, Command, const Token&) {
    Result out;
    out.binding = std::move(binding);
    out.error = QStringLiteral("DDC/CI is available only on Windows");
    return out;
}
#endif
} // namespace wd::ddc
