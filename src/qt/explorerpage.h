// Copyright (c) 2026-present BTCN2 developers
// Distributed under the MIT software license.

#ifndef BITCOIN_QT_EXPLORERPAGE_H
#define BITCOIN_QT_EXPLORERPAGE_H

#include <QDialog>
#include <qt/explorersearch.h>
#include <future>

namespace interfaces { class Node; }
class QLineEdit;
class QLabel;
class QTextBrowser;
class QTimer;
class QPushButton;

/** Lightweight local HTML explorer backed by the in-process node RPC API. */
class ExplorerPage final : public QDialog
{
    Q_OBJECT

public:
    explicit ExplorerPage(interfaces::Node& node, QWidget* parent = nullptr);

    explicit ExplorerPage(Explorer::Rpc rpc, QWidget* parent = nullptr);
    ~ExplorerPage() override;

private Q_SLOTS:
    void refresh();
    void search();

private:
    Explorer::Rpc m_rpc;
    std::future<QString> m_result;
    bool m_show_result{false};
    QLineEdit* m_context{nullptr};
    QPushButton* m_search_button{nullptr};
    QPushButton* m_overview{nullptr};
    QLineEdit* m_search{nullptr};
    QLabel* m_status{nullptr};
    QTextBrowser* m_view{nullptr};
    QTimer* m_timer{nullptr};
};

#endif // BITCOIN_QT_EXPLORERPAGE_H
