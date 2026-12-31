// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "transport.hpp"

namespace wd::live {
// WD_START / WD_READY / WD_PLAY may repeat on a pinned control connection
// only after the peer explicitly acknowledges this capability.
constexpr int version = 1;
constexpr int inputUpdateVersion = 1;

enum class Endpoint { Host, Client };
inline int heartbeatTimeoutMs(const QJsonObject& config, Endpoint endpoint) {
    const bool host = endpoint==Endpoint::Host;
    const bool workspace = config[host ? "workspaceRequest" : "workspaceVersion"].toInt()==1;
    // Keep presentation alive across a brief link renegotiation. Pointer
    // ownership has its own shorter deadline on each desktop.
    const int base = workspace && config["viewOnly"].toBool() ? 7500 : 3500;
    return base + (host ? 0 : 300);
}

inline int findRole(const QJsonArray& rows, const QString& role) {
    for (int i=0; i<rows.size(); ++i)
        if (rows[i].toObject()["role"].toString()==role) return i;
    return -1;
}

inline bool sameEncoding(const QJsonObject& a,const QJsonObject& b) {
    if (a["native"].toBool() || b["native"].toBool()) return false;
    for (const char* k : {"role","width","height","fps","hidpi","yuv444"})
        if (a[k]!=b[k]) return false;
    return true;
}

inline QJsonObject request(const QVariantMap& options) {
    auto p=requestedProfile(options);
    for(const auto& item:options["monitors"].toList()){
        const auto m=item.toMap();
        if(m["enabled"].toBool() && m["source"]!="windows" && m["rotation"].toInt())
            p["localCursor"]=false;
    }
    return p;
}

// Compare only properties consumed by the two ends of the streaming path.
// Audio device and volume live entirely on the client. A bitrate edit has
// its own message. Inventory labels, color theme and shortcuts are local.
inline QJsonObject topology(const QVariantMap& options) {
    auto p=request(options);
    auto rows=p["tracks"].toArray();
    int index=0;
    for (const auto& item:options["monitors"].toList()) {
        const auto m=item.toMap();
        if (!m["enabled"].toBool()) continue;
        auto row=rows[index].toObject();
        row.remove("bitrate");
        row["screen"]=m["screen"].toString();
        row["rotation"]=m["rotation"].toInt();
        rows[index++]=row;
    }
    p["tracks"]=rows;
    return p;
}

// Keep ordering: input coordinates and the captured cursor both refer to
// track slots. Only presentation and encoder options may change in place.
inline QJsonObject inputMap(const QJsonObject& profile) {
    QJsonObject map;
    for (const auto key : {"workspaceRequest","viewOnly","localCursor","relative","macbook"})
        map.insert(key,profile.value(key));
    QJsonArray targets;
    for (const auto& entry : profile["tracks"].toArray()) {
        const auto row=entry.toObject();
        QJsonObject target;
        for (const auto key : {"role","x","y","width","height","screen","rotation","native","park","macInput"})
            target.insert(key,row.value(key));
        targets.append(target);
    }
    map["tracks"]=targets;
    return map;
}

inline bool samePeer(const QVariantMap& a,const QVariantMap& b) {
    return a["host"].toString().trimmed()==b["host"].toString().trimmed() &&
           a["port"].toInt()==b["port"].toInt();
}
} // namespace wd::live
