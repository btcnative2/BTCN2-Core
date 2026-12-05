// Copyright (c) 2026-present BTCN2 developers
// Distributed under the MIT software license.

#include <qt/explorerpage.h>
#include <qt/syncstatus.h>
#include <interfaces/node.h>
#include <univalue.h>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace {
QString Rpc(const Explorer::Rpc& rpc, const char* method) { return QString::fromStdString(rpc(method, UniValue{UniValue::VARR}).write()); }
QString Value(const UniValue& object, const char* key, const QString& fallback = {}) { if (!object.isObject() || !object.exists(key)) return fallback; return QString::fromStdString(object[key].getValStr()).toHtmlEscaped(); }
QString Number(const UniValue& object, const char* key, const QString& fallback = "0") { if (!object.isObject() || !object.exists(key)) return fallback; return QString::fromStdString(object[key].write()).toHtmlEscaped(); }
}

ExplorerPage::ExplorerPage(interfaces::Node& node, QWidget* parent)
    : ExplorerPage([&node](const char* method, const UniValue& params) { return node.executeRpc(method, params, ""); }, parent)
{
}

ExplorerPage::~ExplorerPage()
{
    // The in-process node must outlive its outstanding read-only lookup.
    if (m_result.valid()) m_result.wait();
}

ExplorerPage::ExplorerPage(Explorer::Rpc rpc, QWidget* parent) : QDialog(parent), m_rpc(std::move(rpc))
{
    setWindowTitle(tr("BTCN2 Explorer")); resize(980, 680);
    auto* root = new QVBoxLayout(this); auto* search_row = new QHBoxLayout();
    m_search = new QLineEdit(this);
    m_search->setObjectName("explorerQuery");
    m_search->setPlaceholderText(tr("Block height, block hash, TXID, or BTCN2 address"));
    m_search_button = new QPushButton(tr("Search"), this);
    m_overview = new QPushButton(tr("Overview"), this);
    search_row->addWidget(m_search, 1);
    search_row->addWidget(m_search_button);
    search_row->addWidget(m_overview);
    root->addLayout(search_row);
    m_context = new QLineEdit(this);
    m_context->setObjectName("explorerBlockContext");
    m_context->setPlaceholderText(tr("For a TXID without txindex: containing block height or hash (optional)"));
    root->addWidget(m_context);
    auto* help = new QLabel(tr("Local node only. Addresses scan unspent outputs, not full history. Confirmed TXIDs need txindex or their containing block. Large scans may take time; let the lookup finish before exiting."), this);
    help->setWordWrap(true);
    root->addWidget(help);
    m_status = new QLabel(this); root->addWidget(m_status); m_view = new QTextBrowser(this); m_view->setOpenExternalLinks(false); root->addWidget(m_view, 1);
    connect(m_search_button, &QPushButton::clicked, this, &ExplorerPage::search); connect(m_search, &QLineEdit::returnPressed, this, &ExplorerPage::search);
    connect(m_context, &QLineEdit::returnPressed, this, &ExplorerPage::search);
    connect(m_overview, &QPushButton::clicked, this, [this] { m_show_result = false; refresh(); });
    m_timer = new QTimer(this); m_timer->setInterval(2000); connect(m_timer, &QTimer::timeout, this, &ExplorerPage::refresh); m_timer->start(); refresh();
}

void ExplorerPage::refresh()
{
    if (m_result.valid()) {
        if (m_result.wait_for(std::chrono::milliseconds{0}) != std::future_status::ready) return;
        try {
            m_view->setHtml(m_result.get());
            m_status->setText(tr("Lookup complete - local node snapshot"));
        } catch (const UniValue& error) {
            m_status->setText(tr("Lookup failed"));
            m_view->setHtml(QStringLiteral("<h2>Lookup failed</h2><p>%1</p>").arg(Explorer::Error(error).toHtmlEscaped()));
        } catch (const std::exception& error) {
            m_status->setText(tr("Lookup failed"));
            m_view->setHtml(QStringLiteral("<h2>Lookup failed</h2><p>%1</p>").arg(QString::fromUtf8(error.what()).toHtmlEscaped()));
        }
        m_search_button->setEnabled(true);
        m_overview->setEnabled(true);
    }
    if (m_show_result) return;
    try {
        UniValue info; info.read(Rpc(m_rpc, "getblockchaininfo").toStdString()); UniValue mempool; mempool.read(Rpc(m_rpc, "getmempoolinfo").toStdString()); UniValue peers; peers.read(Rpc(m_rpc, "getpeerinfo").toStdString());
        const QString blocks=Number(info,"blocks"), headers=Number(info,"headers"), hash=Value(info,"bestblockhash",tr("unknown")), chain=Value(info,"chain",tr("unknown")), difficulty=Number(info,"difficulty"), progress=GUIUtil::BlockSyncStatus(info).toHtmlEscaped()+"<br>"+GUIUtil::RandomXSyncStatus(info).toHtmlEscaped(), mempool_size=Number(mempool,"size");
        QString latest_block=tr("No block data available");
        if (info.exists("blocks") && info["blocks"].isNum()) { UniValue args(UniValue::VARR); args.push_back(info["blocks"].getInt<int>()); const auto block_hash=m_rpc("getblockhash",args); UniValue block_args(UniValue::VARR); block_args.push_back(block_hash.get_str()); block_args.push_back(1); const auto block=m_rpc("getblock",block_args); latest_block=QStringLiteral("<div class='block'><b>Block #%1</b><br>Hash: <code>%2</code><br>Time: %3<br>Transactions: %4</div>").arg(blocks,QString::fromStdString(block["hash"].get_str()).toHtmlEscaped(),QDateTime::fromSecsSinceEpoch(block["time"].getInt<int64_t>()).toLocalTime().toString(Qt::ISODate),block.exists("nTx")?QString::number(block["nTx"].getInt<int>()):QStringLiteral("?")); }
        m_status->setText(tr("Chain: %1  |  Blocks: %2/%3  |  Peers: %4  |  Mempool: %5 tx").arg(chain,blocks,headers,QString::number(peers.size()),mempool_size));
        m_view->setHtml(QStringLiteral(R"HTML(<html><head><style>body{font-family:Segoe UI,Arial;background:#07110f;color:#e5eee8;margin:0}.shell{padding:22px 26px;background:linear-gradient(140deg,#07110f,#0c1d18 55%,#10261e)}.brand{color:#f3c969;font-size:25px;font-weight:700;letter-spacing:1px}.brand span{color:#a7c9bb;font-weight:400}.nav{margin:10px 0 24px;color:#91b7a7;font-size:12px;letter-spacing:.5px}.nav b{color:#f3c969;margin-right:18px}h1{font-size:30px;margin:0 0 5px;color:#f2f6ef}h2{font-size:17px;color:#f3c969;margin:22px 0 10px}.subtitle{color:#91b7a7;margin:0 0 20px}.grid{display:grid;grid-template-columns:repeat(4,1fr);gap:10px}.card,.block{background:#10231c;border:1px solid #275442;border-radius:7px;padding:14px;box-shadow:0 8px 22px #02080655}.value{font-size:20px;color:#fff;margin-top:6px}.accent{color:#7ee0a9}.yellow{color:#f3c969}code{color:#8ee6a8;word-break:break-all}.muted{color:#91b7a7;font-size:12px}.columns{display:grid;grid-template-columns:2fr 1fr;gap:12px}.tag{color:#07110f;background:#7ee0a9;padding:3px 7px;border-radius:10px;font-size:11px;font-weight:700}</style></head><body><div class='shell'><div class='brand'>BTCN2 <span>NETWORK EXPLORER</span></div><div class='nav'><b>OVERVIEW</b> BLOCKS &nbsp; TRANSACTIONS &nbsp; MEMPOOL &nbsp; MINING &nbsp; NETWORK</div><h1>Blockchain at a glance</h1><p class='subtitle'>Native BTCN2 chain data from your local node</p><div class='grid'><div class='card'><div class='muted'>CHAIN</div><div class='value accent'>%1</div></div><div class='card'><div class='muted'>ACTIVE BLOCKS</div><div class='value'>%2</div><div class='muted'>headers %3</div></div><div class='card'><div class='muted'>DIFFICULTY</div><div class='value yellow'>%4</div></div><div class='card'><div class='muted'>PEERS</div><div class='value'>%9</div></div></div><div class='columns'><div><h2>Latest block <span class='tag'>LIVE</span></h2>%6</div><div><h2>Mempool</h2><div class='card'><div class='value accent'>%8 tx</div><p class='muted'>Waiting for confirmation</p></div><h2>Sync status</h2><div class='card'><div class='value'>%5</div><p class='muted'>Known headers and independent RandomX audit; not an ETA</p></div></div></div><h2>Best block hash</h2><div class='card'><code>%7</code></div><p class='muted'>BTCN2 Explorer · auto-refresh 2s · local node data · Administrative RPC is not exposed to the Internet.</p></div></body></html>)HTML").arg(chain,blocks,headers,difficulty,progress,latest_block,hash,mempool_size,QString::number(peers.size())));
    } catch (const UniValue& error) {
        m_status->setText(tr("Explorer is not ready"));
        m_view->setHtml(QStringLiteral("<h2>Node is not ready</h2><p>%1</p>").arg(Explorer::Error(error).toHtmlEscaped()));
    } catch (const std::exception& e) { m_status->setText(tr("Explorer is not ready")); m_view->setHtml(QStringLiteral("<h2>Node is not ready</h2><p>%1</p>").arg(QString::fromUtf8(e.what()).toHtmlEscaped())); }
}

void ExplorerPage::search()
{
    const QString query = m_search->text().trimmed();
    if (query.isEmpty() || m_result.valid()) return;
    m_show_result = true;
    m_search_button->setEnabled(false);
    m_overview->setEnabled(false);
    m_status->setText(tr("Looking up local chain data..."));
    m_view->setHtml(tr("<p>Lookup in progress. Address UTXO scans may take time.</p>"));
    try {
        m_result = std::async(std::launch::async, [rpc = m_rpc, query, context = m_context->text()] {
            return Explorer::Search(rpc, query, context);
        });
    } catch (const std::exception& error) {
        m_search_button->setEnabled(true);
        m_overview->setEnabled(true);
        m_status->setText(tr("Lookup failed"));
        m_view->setHtml(QStringLiteral("<p>%1</p>").arg(QString::fromUtf8(error.what()).toHtmlEscaped()));
    }
}
