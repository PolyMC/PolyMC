// SPDX-License-Identifier: GPL-3.0-only

#include "SharedInstancesPage.h"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "Application.h"
#include "p2p/ModpackShareManager.h"

using namespace Qt::StringLiterals;

using ShareState = ModpackShare::State;

namespace
{
constexpr int ShareIdRole = Qt::UserRole;
}

SharedInstancesPage::SharedInstancesPage(QWidget* parent)
    : QWidget(parent), m_shares(APPLICATION->modpackShares())
{
    auto* layout = new QVBoxLayout(this);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(u"sharesTree"_s);
    m_tree->setColumnCount(4);
    m_tree->setRootIsDecorated(false);
    m_tree->setAlternatingRowColors(true);
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    layout->addWidget(m_tree);

    auto* code_layout = new QHBoxLayout();
    m_code_label = new QLabel(this);
    m_code = new QLineEdit(this);
    m_code->setObjectName(u"codeEdit"_s);
    m_code->setReadOnly(true);
    m_code_label->setBuddy(m_code);
    m_copy = new QPushButton(this);
    m_copy->setObjectName(u"copyButton"_s);
    m_stop = new QPushButton(this);
    m_stop->setObjectName(u"stopButton"_s);
    m_stop->setAutoDefault(false);
    code_layout->addWidget(m_code_label);
    code_layout->addWidget(m_code);
    code_layout->addWidget(m_copy);
    code_layout->addWidget(m_stop);
    layout->addLayout(code_layout);

    m_hint = new QLabel(this);
    m_hint->setWordWrap(true);
    layout->addWidget(m_hint);

    connect(m_copy, &QPushButton::clicked, this,
            &SharedInstancesPage::copyCode);
    connect(m_stop, &QPushButton::clicked, this,
            &SharedInstancesPage::stopSharing);
    connect(m_tree, &QTreeWidget::currentItemChanged, this,
            &SharedInstancesPage::updateSelection);
    connect(m_shares, &ModpackShareManager::changed, this,
            &SharedInstancesPage::updateList);

    retranslate();
}

QIcon SharedInstancesPage::icon() const
{
    return APPLICATION->getThemedIcon(u"share"_s);
}

void SharedInstancesPage::retranslate()
{
    m_tree->setHeaderLabels(
        {tr("Instance"), tr("Availability"), tr("Status"), tr("Downloads")});
    m_code_label->setText(tr("Share &code:"));
    m_copy->setText(tr("C&opy"));
    m_stop->setText(tr("&Stop Sharing"));
    updateList();
}

QString SharedInstancesPage::selectedId() const
{
    const auto* item = m_tree->currentItem();
    return item ? item->data(0, ShareIdRole).toString() : QString();
}

void SharedInstancesPage::updateList()
{
    const auto& shares = m_shares->shares();
    // Shares are only added at the end, so this keeps the selection unless one
    // was removed
    for (int i = m_tree->topLevelItemCount() - 1; i >= 0; i--)
    {
        const auto id =
            m_tree->topLevelItem(i)->data(0, ShareIdRole).toString();
        if (!m_shares->find(id))
        {
            delete m_tree->takeTopLevelItem(i);
        }
    }

    for (size_t i = 0; i < shares.size(); i++)
    {
        const auto& share = *shares[i];
        auto* item = m_tree->topLevelItem(static_cast<int>(i));
        if (!item)
        {
            item = new QTreeWidgetItem(m_tree);
            item->setData(0, ShareIdRole, share.id);
        }
        item->setText(0, share.name);
        item->setText(1, share.permanent ? tr("Permanent") : tr("Temporary"));
        switch (share.state)
        {
            case ShareState::Connecting:
                item->setText(2, tr("Connecting..."));
                break;
            case ShareState::Online:
                item->setText(2, share.activeDownloads > 0
                                     ? tr("%n downloading", nullptr,
                                          share.activeDownloads)
                                     : tr("Available"));
                break;
            case ShareState::Failed:
                item->setText(2, tr("Failed"));
                item->setToolTip(2, share.error);
                break;
        }
        item->setText(3, QString::number(share.completedDownloads));
    }
    if (!m_tree->currentItem() && m_tree->topLevelItemCount() > 0)
    {
        // The newest one
        m_tree->setCurrentItem(
            m_tree->topLevelItem(m_tree->topLevelItemCount() - 1));
    }
    updateSelection();
}

void SharedInstancesPage::updateSelection()
{
    const auto* selected = m_shares->find(selectedId());

    const QString code = selected ? selected->code : QString();
    // Setting it would clear the selected text
    if (m_code->text() != code)
    {
        m_code->setText(code);
        m_code->setCursorPosition(0);
        m_copy->setText(tr("C&opy"));
    }
    m_copy->setEnabled(!code.isEmpty());
    m_stop->setEnabled(selected);

    if (!selected)
    {
        m_hint->setText(
            tr("You aren't sharing any instances. Right-click an instance "
               "and choose \"Share Instance\" to share one."));
    }
    else if (selected->state == ShareState::Failed)
    {
        m_hint->setText(tr("Sharing failed: %1").arg(selected->error));
    }
    else if (selected->permanent)
    {
        m_hint->setText(
            tr("Others can import this code with Add Instance > Import "
               "Modpack while your launcher is running. The code stays the "
               "same until you stop sharing."));
    }
    else
    {
        m_hint->setText(
            tr("Others can import this code with Add Instance > Import "
               "Modpack. It stops working when you stop sharing or close the "
               "launcher."));
    }
}

void SharedInstancesPage::copyCode()
{
    QApplication::clipboard()->setText(m_code->text());
    m_copy->setText(tr("Copied"));
}

void SharedInstancesPage::stopSharing()
{
    const auto id = selectedId();
    const auto response = QMessageBox::question(
        this, tr("Stop sharing"),
        tr("The share code of %1 will stop working for good. Stop sharing it?")
            .arg(m_tree->currentItem()->text(0)));
    if (response == QMessageBox::Yes)
    {
        m_shares->remove(id);
    }
}
