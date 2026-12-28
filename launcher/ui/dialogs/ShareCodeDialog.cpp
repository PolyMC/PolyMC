// SPDX-License-Identifier: GPL-3.0-only

#include "ShareCodeDialog.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "Application.h"
#include "p2p/ModpackShareManager.h"
#include "ui/GuiUtil.h"

using namespace Qt::StringLiterals;

ShareCodeDialog::ShareCodeDialog(QString share_id, QWidget* parent)
    : QDialog(parent),
      m_share_id(std::move(share_id)),
      m_shares(APPLICATION->modpackShares())
{
    setWindowTitle(tr("Share code"));
    setMinimumWidth(480);

    auto* layout = new QVBoxLayout(this);
    m_status = new QLabel(tr("Creating the share code..."), this);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);

    m_code = new QLineEdit(this);
    m_code->setObjectName(u"codeEdit"_s);
    m_code->setReadOnly(true);
    layout->addWidget(m_code);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok, this);
    // Not in the button box, where the order depends on the desktop
    m_copy = new QPushButton(tr("&Copy"), this);
    m_copy->setObjectName(u"copyButton"_s);
    m_copy->setAutoDefault(false);
    m_copy->setEnabled(false);
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    buttons->button(QDialogButtonBox::Ok)->setFocus();
    auto* button_layout = new QHBoxLayout();
    button_layout->addStretch();
    buttons->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    button_layout->addWidget(m_copy);
    button_layout->addWidget(buttons);
    layout->addLayout(button_layout);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(m_copy, &QPushButton::clicked, this, &ShareCodeDialog::copyClicked);
    connect(m_shares, &ModpackShareManager::changed, this,
            &ShareCodeDialog::updateCode);
    updateCode();
}

void ShareCodeDialog::updateCode()
{
    const auto* share = m_shares->find(m_share_id);
    if (!share)
    {
        return;
    }
    if (share->state == ModpackShare::State::Failed)
    {
        m_status->setText(tr("Sharing failed: %1").arg(share->error));
        // The error can need more than one line
        adjustSize();
    }
    // This also runs when someone downloads it. Don't overwrite the clipboard
    // again then.
    else if (m_code->text().isEmpty() && !share->code.isEmpty())
    {
        m_code->setText(share->code);
        m_code->setCursorPosition(0);
        m_copy->setEnabled(true);
        copy();
    }
}

void ShareCodeDialog::copyClicked()
{
    copy();
    m_copy->setText(tr("Copied"));
}

void ShareCodeDialog::copy()
{
    GuiUtil::setClipboardText(m_code->text());
    m_status->setText(tr("The share code was copied to the clipboard."));
}
