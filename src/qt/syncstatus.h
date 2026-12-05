// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see the accompanying file COPYING.

#ifndef BITCOIN_QT_SYNCSTATUS_H
#define BITCOIN_QT_SYNCSTATUS_H

#include <univalue.h>
#include <QCoreApplication>
#include <QString>
#include <algorithm>

namespace GUIUtil {
inline QString BlockSyncStatus(const UniValue& info)
{
    const int height{info["blocks"].getInt<int>()};
    const int headers{info["headers"].getInt<int>()};
    QString state;
    if (headers <= 0) {
        state = QCoreApplication::translate("SyncStatus", "Waiting for headers");
    } else if (height < headers) {
        state = QCoreApplication::translate("SyncStatus", "Synchronizing blocks");
    } else if (info["initialblockdownload"].get_bool()) {
        state = QCoreApplication::translate("SyncStatus", "Known headers reached; initial download still active");
    } else if (info["randomx_background_required"].get_bool() && info["randomx_background_remaining"].getInt<int>() > 0) {
        state = QCoreApplication::translate("SyncStatus", "Known headers synced; RandomX audit pending");
    } else {
        state = QCoreApplication::translate("SyncStatus", "Synced to known headers");
    }
    const double percent{headers > 0 ? std::clamp(100.0 * height / headers, 0.0, 100.0) : 0.0};
    return QCoreApplication::translate("SyncStatus", "%1: %2 / %3 (%4% by block count)")
        .arg(state).arg(height).arg(std::max(0, headers)).arg(percent, 0, 'f', 2);
}

inline QString RandomXSyncStatus(const UniValue& info)
{
    const int height{info["blocks"].getInt<int>()};
    const int audited{std::clamp(info["randomx_background_height"].getInt<int>(), 0, height)};
    if (!info["randomx_background_required"].get_bool()) {
        return QCoreApplication::translate("SyncStatus", "RandomX foreground validation; independent background audit %1 / %2 (not required by current mode)")
            .arg(audited).arg(height);
    }
    if (height > audited) {
        return QCoreApplication::translate("SyncStatus", "RandomX background audit: %1 / %2; %3 blocks pending - history remains provisional")
            .arg(audited).arg(height).arg(height - audited);
    }
    return QCoreApplication::translate("SyncStatus", "RandomX background audit: %1 / %2 - fully verified through the local tip")
        .arg(audited).arg(height);
}
} // namespace GUIUtil

#endif // BITCOIN_QT_SYNCSTATUS_H
