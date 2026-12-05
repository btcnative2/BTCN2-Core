// Copyright (c) 2026-present BTCN2 developers
// Distributed under the MIT software license.

#ifndef BITCOIN_QT_EXPLORERSEARCH_H
#define BITCOIN_QT_EXPLORERSEARCH_H

#include <qt/syncstatus.h>
#include <univalue.h>
#include <QRegularExpression>
#include <QString>
#include <functional>
#include <limits>
#include <stdexcept>

namespace Explorer {
using Rpc = std::function<UniValue(const char*, const UniValue&)>;

inline QString Error(const UniValue& error)
{
    return error.isObject() && error["message"].isStr()
        ? QString::fromStdString(error["message"].get_str())
        : QString::fromStdString(error.write());
}

inline std::string BlockHash(const Rpc& rpc, const QString& input)
{
    static const QRegularExpression height{QStringLiteral("^[0-9]+$")};
    static const QRegularExpression hash{QStringLiteral("^[0-9a-fA-F]{64}$")};
    if (hash.match(input).hasMatch()) return input.toLower().toStdString();
    bool ok{false};
    const auto number = input.toULongLong(&ok);
    if (!height.match(input).hasMatch() || !ok || number > std::numeric_limits<int>::max()) {
        throw std::runtime_error("Enter a block height or a 64-character hexadecimal block hash.");
    }
    UniValue args{UniValue::VARR};
    args.push_back(static_cast<int>(number));
    return rpc("getblockhash", args).get_str();
}

/** Local, read-only lookup. Address results are UTXOs, not address history. */
inline QString Search(const Rpc& rpc, QString query, QString context)
{
    query = query.trimmed();
    context = context.trimmed();
    static const QRegularExpression hash{QStringLiteral("^[0-9a-fA-F]{64}$")};
    static const QRegularExpression height{QStringLiteral("^[0-9]+$")};
    UniValue args{UniValue::VARR};
    UniValue result;
    QString title;
    QString note;
    if (hash.match(query).hasMatch() && !context.isEmpty()) {
        args.push_back(query.toLower().toStdString());
        args.push_back(true);
        args.push_back(BlockHash(rpc, context));
        result = rpc("getrawtransaction", args);
        title = QStringLiteral("Transaction");
    } else if (height.match(query).hasMatch() || hash.match(query).hasMatch()) {
        args.push_back(BlockHash(rpc, query));
        args.push_back(2);
        try {
            result = rpc("getblock", args);
            title = QStringLiteral("Block (decoded transactions included)");
        } catch (const UniValue& error) {
            // Only an unknown block hash may instead be a TXID. Keep read/prune errors.
            if (!hash.match(query).hasMatch() || !error["code"].isNum() || error["code"].getInt<int>() != -5) throw;
            args = UniValue{UniValue::VARR};
            args.push_back(query.toLower().toStdString());
            args.push_back(true);
            result = rpc("getrawtransaction", args);
            title = QStringLiteral("Transaction");
        }
    } else {
        args.push_back(query.toStdString());
        const auto valid = rpc("validateaddress", args);
        if (!valid["isvalid"].isBool() || !valid["isvalid"].get_bool()) {
            throw std::runtime_error("Invalid BTCN2 address, block height, block hash or TXID.");
        }
        args = UniValue{UniValue::VARR};
        args.push_back("start");
        UniValue descriptors{UniValue::VARR};
        descriptors.push_back("addr(" + query.toStdString() + ")");
        args.push_back(descriptors);
        result = rpc("scantxoutset", args);
        if (!result["success"].isBool() || !result["success"].get_bool()) {
            throw std::runtime_error("Address scan did not complete. Retry when the node is ready.");
        }
        title = QStringLiteral("Address: local unspent outputs");
        note = QStringLiteral("UTXO snapshot at the returned height/bestblock; includes immature coinbase outputs. "
                              "Not full address history or a spendable wallet balance; mempool changes are not included.");
    }
    const auto info = rpc("getblockchaininfo", UniValue{UniValue::VARR});
    return QStringLiteral("<h2>%1</h2><p>%2<br>%3</p><p>%4</p><pre>%5</pre>")
        .arg(title.toHtmlEscaped(), GUIUtil::BlockSyncStatus(info).toHtmlEscaped(),
             GUIUtil::RandomXSyncStatus(info).toHtmlEscaped(), note.toHtmlEscaped(),
             QString::fromStdString(result.write(2)).toHtmlEscaped());
}
} // namespace Explorer

#endif // BITCOIN_QT_EXPLORERSEARCH_H
