// Copyright (c) 2026-present BTCN2 developers
// Distributed under the MIT software license.

#ifndef BITCOIN_QT_EXPLORERPAGE_H
#define BITCOIN_QT_EXPLORERPAGE_H

#include <QDialog>

namespace interfaces { class Node; }
class QLineEdit;
class QLabel;
class QTextBrowser;
class QTimer;

/** Lightweight local HTML explorer backed by the in-process node RPC API. */
class ExplorerPage final : public QDialog
{
    Q_OBJECT

public:
    explicit ExplorerPage(interfaces::Node& node, QWidget* parent = nullptr);

private Q_SLOTS:
    void refresh();
    void search();

private:
    interfaces::Node& m_node;
    QLineEdit* m_search{nullptr};
    QLabel* m_status{nullptr};
    QTextBrowser* m_view{nullptr};
    QTimer* m_timer{nullptr};
};

#endif // BITCOIN_QT_EXPLORERPAGE_H
