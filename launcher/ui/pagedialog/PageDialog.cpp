/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "PageDialog.h"
#include "Logging.h"

#include <QDialogButtonBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QKeyEvent>
#include <QCloseEvent>
#include <QKeySequence>
#include <QByteArray>
#include <QDebug>

#include "Application.h"
#include "settings/SettingsObject.h"

#include "ui/widgets/PageContainer.h"

using namespace Qt::StringLiterals;

PageDialog::PageDialog(BasePageProvider* provider, const QString& id,
                       QWidget* parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("PageDialog"));
    setWindowTitle(provider->dialogTitle());
    m_container = new PageContainer(provider, id, this);

    QVBoxLayout* main_layout = new QVBoxLayout;
    main_layout->addWidget(m_container);
    main_layout->setSpacing(0);
    main_layout->setContentsMargins(0, 0, 0, 0);
    setLayout(main_layout);

    QDialogButtonBox* buttons =
        new QDialogButtonBox(QDialogButtonBox::Help | QDialogButtonBox::Close);
    buttons->setObjectName(QStringLiteral("buttonBox"));
    buttons->button(QDialogButtonBox::Close)
        ->setObjectName(QStringLiteral("closeButton"));
    buttons->button(QDialogButtonBox::Help)
        ->setObjectName(QStringLiteral("helpButton"));
    buttons->button(QDialogButtonBox::Close)->setDefault(true);
    buttons->setContentsMargins(6, 0, 6, 0);
    m_container->addButtons(buttons);

    connect(buttons->button(QDialogButtonBox::Close), &QPushButton::clicked,
            this, &PageDialog::close);
    connect(buttons->button(QDialogButtonBox::Help), &QPushButton::clicked,
            m_container, &PageContainer::help);

    restoreGeometry(QByteArray::fromBase64(
        APPLICATION->settings()->get(u"PagedGeometry"_s).toByteArray()));
}

void PageDialog::keyPressEvent(QKeyEvent* event)
{
    if (event->matches(QKeySequence::Cancel))
    {
        close();
        return;
    }
    QDialog::keyPressEvent(event);
}

void PageDialog::closeEvent(QCloseEvent* event)
{
    qCDebug(lcLauncher) << "Paged dialog close requested";
    if (m_container->prepareToClose())
    {
        qCDebug(lcLauncher) << "Paged dialog close approved";
        APPLICATION->settings()->set(u"PagedGeometry"_s,
                                     saveGeometry().toBase64());
        qCDebug(lcLauncher) << "Paged dialog geometry saved";
        QDialog::closeEvent(event);
    }
    else
    {
        // Close events are accepted by default, so this has to be explicit to
        // keep the dialog open
        event->ignore();
    }
}

#include "moc_PageDialog.cpp"
