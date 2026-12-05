// Copyright (c) 2026-present BTCN2 developers
// Distributed under the MIT software license.

#include <qt/explorerpage.h>
#include <QApplication>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QPushButton>
#include <QProcess>
#include <QTextBrowser>
#include <QThread>
#include <atomic>
#include <iostream>
#include <stdexcept>

namespace {
void Check(bool ok) { if (!ok) throw std::runtime_error("Explorer regression check failed"); }
UniValue Json(const char* value) { UniValue out; Check(out.read(value)); return out; }
const std::string BLOCK(64, 'a'), TX(64, 'b');

UniValue FakeRpc(const char* name, const UniValue& args)
{
    const std::string method{name};
    if (method == "getblockchaininfo") return Json(R"({"blocks":5,"headers":8,"chain":"regtest","bestblockhash":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","difficulty":1,"randomx_background_height":2,"randomx_background_required":true})");
    if (method == "getpeerinfo") return Json("[]");
    if (method == "getmempoolinfo") return Json("{\"size\":0}");
    if (method == "getblockhash") {
        if (args[0].getInt<int>() > 5) throw Json(R"({"code":-8,"message":"Block height out of range"})");
        return UniValue{BLOCK};
    }
    if (method == "getblock") {
        if (args[0].get_str() != BLOCK) throw Json(R"({"code":-5,"message":"Block not found"})");
        return Json(R"({"hash":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","height":5,"time":1,"nTx":1,"tx":[{"txid":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}]})");
    }
    if (method == "getrawtransaction") {
        Check(args[1].get_bool());
        if (args.size() == 2) throw Json(R"({"code":-5,"message":"Use -txindex or provide a block hash"})");
        Check(args[2].get_str() == BLOCK);
        return Json(R"({"txid":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","confirmations":1})");
    }
    if (method == "validateaddress") return Json(args[0].get_str() == "valid-address" ? "{\"isvalid\":true}" : "{\"isvalid\":false}");
    if (method == "scantxoutset") {
        Check(args[0].get_str() == "start" && args[1][0].get_str() == "addr(valid-address)");
        return Json(R"({"success":true,"height":5,"unspents":[{"amount":50}],"total_amount":50})");
    }
    throw std::runtime_error("Unexpected RPC");
}

template<typename F> void Wait(F ready)
{
    QElapsedTimer timer;
    timer.start();
    while (!ready()) {
        Check(timer.elapsed() < 8000);
        QApplication::processEvents();
        QThread::msleep(5);
    }
}
}

int main(int argc, char* argv[])
{
    qputenv("QT_QPA_PLATFORM", "minimal");
    QApplication app{argc, argv};
    try {
        // Exercise the identical lookup backend against an isolated real regtest node.
        if (argc == 7 && std::string{argv[1]} == "--rpc") {
            const Explorer::Rpc rpc = [&](const char* name, const UniValue& args) {
                QStringList command{QStringLiteral("-regtest=1"), QStringLiteral("-dnaprivatetestnet=1"),
                    QStringLiteral("-datadir=") + QString::fromUtf8(argv[3]),
                    QStringLiteral("-rpcport=") + QString::fromUtf8(argv[4]), QString::fromLatin1(name)};
                for (const auto& arg : args.getValues()) command << QString::fromStdString(arg.isStr() ? arg.get_str() : arg.write());
                QProcess cli;
                cli.start(QString::fromUtf8(argv[2]), command);
                if (!cli.waitForFinished(120000)) throw std::runtime_error("CLI timeout");
                if (cli.exitCode() != 0) {
                    const QString message = QString::fromUtf8(cli.readAllStandardError());
                    const QRegularExpression pattern{QStringLiteral("error code: (-?[0-9]+)\\s+error message:\\s*(.*)"), QRegularExpression::DotMatchesEverythingOption};
                    const auto match = pattern.match(message);
                    if (!match.hasMatch()) throw std::runtime_error(message.toStdString());
                    UniValue error{UniValue::VOBJ};
                    error.pushKV("code", match.captured(1).toInt());
                    error.pushKV("message", match.captured(2).trimmed().toStdString());
                    throw error;
                }
                const auto output = cli.readAllStandardOutput();
                if (std::string{name} == "getblockhash") return UniValue{QString::fromUtf8(output).trimmed().toStdString()};
                UniValue value;
                if (!value.read(output.toStdString())) throw std::runtime_error("Invalid RPC JSON");
                return value;
            };
            std::cout << Explorer::Search(rpc, QString::fromUtf8(argv[5]), QString::fromUtf8(argv[6])).toStdString();
            return 0;
        }
        const auto search = [](QString query, QString context = {}) { return Explorer::Search(FakeRpc, query, context); };
        Check(search("0").contains("decoded transactions"));
        Check(search(" 5 ").contains("decoded transactions"));
        Check(search(QString::fromStdString(BLOCK).toUpper()).contains("decoded transactions"));
        Check(search(QString::fromStdString(BLOCK)).contains("decoded transactions"));
        Check(search(QString::fromStdString(TX), "5").contains("confirmations"));
        Check(search(QString::fromStdString(TX), QString::fromStdString(BLOCK)).contains("confirmations"));
        Check(search("valid-address").contains("Not full address history"));
        for (const QString bad : {QStringLiteral("-1"), QStringLiteral("99999999999999999999999999999"), QStringLiteral("bad-address"), QStringLiteral("<script>bad</script>")}) {
            bool failed{false};
            try { search(bad); } catch (...) { failed = true; }
            Check(failed);
        }
        try { search(QString::fromStdString(TX)); Check(false); }
        catch (const UniValue& error) { Check(Explorer::Error(error).contains("txindex")); }
        try { search("6"); Check(false); }
        catch (const UniValue& error) { Check(error["code"].getInt<int>() == -8); }
        // A pruned/read error must never silently fall back to transaction lookup.
        try {
            Explorer::Search([](const char*, const UniValue&) -> UniValue { throw Json(R"({"code":-1,"message":"Block not available: pruned data"})"); }, QString::fromStdString(BLOCK), {});
            Check(false);
        } catch (const UniValue& error) { Check(error["code"].getInt<int>() == -1); }
        try {
            Explorer::Search([](const char* name, const UniValue& args) {
                if (std::string{name} == "scantxoutset") return Json("{\"success\":false}");
                return FakeRpc(name, args);
            }, "valid-address", {});
            Check(false);
        } catch (const std::runtime_error& error) { Check(QString::fromUtf8(error.what()).contains("did not complete")); }

        const auto mempool = Explorer::Search([](const char* name, const UniValue& args) {
            if (std::string{name} == "getrawtransaction") return Json("{\"txid\":\"<unsafe>\"}");
            return FakeRpc(name, args);
        }, QString::fromStdString(TX), {});
        Check(mempool.contains("&lt;unsafe&gt;") && !mempool.contains("<unsafe>"));
        try {
            Explorer::Search([](const char* name, const UniValue& args) {
                if (std::string{name} == "scantxoutset") throw Json(R"({"code":-8,"message":"Scan already in progress"})");
                return FakeRpc(name, args);
            }, "valid-address", {});
            Check(false);
        } catch (const UniValue& error) { Check(Explorer::Error(error).contains("already in progress")); }

        std::atomic<bool> release{false}, worker{false};
        ExplorerPage page{[&](const char* name, const UniValue& args) {
            if (std::string{name} == "scantxoutset") {
                worker = QThread::currentThread() != app.thread();
                while (!release) QThread::msleep(5);
            }
            return FakeRpc(name, args);
        }};
        auto* query = page.findChild<QLineEdit*>("explorerQuery");
        auto* view = page.findChild<QTextBrowser*>();
        Check(query && view);
        query->setText("valid-address");
        Check(QMetaObject::invokeMethod(&page, "search", Qt::DirectConnection));
        Wait([&] { return worker.load(); });
        Check(view->toPlainText().contains("in progress"));
        query->setText("1");
        QMetaObject::invokeMethod(&page, "search", Qt::DirectConnection);
        Check(view->toPlainText().contains("in progress"));
        release = true;
        Wait([&] { QMetaObject::invokeMethod(&page, "refresh", Qt::DirectConnection); return view->toPlainText().contains("unspent outputs"); });
        const auto result = view->toPlainText();
        QMetaObject::invokeMethod(&page, "refresh", Qt::DirectConnection);
        Check(view->toPlainText() == result);
        for (auto* button : page.findChildren<QPushButton*>()) if (button->text() == "Overview") button->click();
        Check(view->toPlainText().contains("Blockchain at a glance"));
        query->setText(QString::fromStdString(TX));
        QMetaObject::invokeMethod(&page, "search", Qt::DirectConnection);
        Wait([&] { QMetaObject::invokeMethod(&page, "refresh", Qt::DirectConnection); return view->toPlainText().contains("txindex"); });
        ExplorerPage unavailable{[](const char*, const UniValue&) -> UniValue { throw Json(R"({"code":-28,"message":"Loading <node>"})"); }};
        Check(unavailable.findChild<QTextBrowser*>()->toPlainText().contains("Loading <node>"));
        std::cout << "PASS: Explorer routing, RPC failures, escaping, background scan, persistent results and overview\n";
        return 0;
    } catch (const UniValue& error) {
        std::cerr << Explorer::Error(error).toStdString() << '\n';
        return 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
