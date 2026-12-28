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

#include <QKeyEvent>
#include <QPushButton>
#include <QFileDialog>
#include <QAbstractItemView>
#include <QDialogButtonBox>
#include <QListView>
#include <QSize>
#include <QStringList>
#include <QVBoxLayout>

#include "Application.h"

#include "IconPickerDialog.h"

#include "ui/instanceview/InstanceDelegate.h"

#include "icons/IconList.h"
#include "icons/IconUtils.h"
#include <DesktopServices.h>

IconPickerDialog::IconPickerDialog(QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("Pick icon"));
    resize(676, 555);
    setWindowModality(Qt::WindowModal);

    auto* layout = new QVBoxLayout(this);
    m_icon_view = new QListView(this);
    m_icon_view->setAccessibleName(tr("Icons"));
    layout->addWidget(m_icon_view);

    auto* button_box = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, Qt::Horizontal, this);
    connect(button_box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(button_box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(button_box);

    auto* contents_widget = m_icon_view;
    contents_widget->setViewMode(QListView::IconMode);
    contents_widget->setFlow(QListView::LeftToRight);
    contents_widget->setIconSize(QSize(48, 48));
    contents_widget->setMovement(QListView::Static);
    contents_widget->setResizeMode(QListView::Adjust);
    contents_widget->setSelectionMode(QAbstractItemView::SingleSelection);
    contents_widget->setSpacing(5);
    contents_widget->setWordWrap(false);
    contents_widget->setWrapping(true);
    contents_widget->setUniformItemSizes(true);
    contents_widget->setTextElideMode(Qt::ElideRight);
    contents_widget->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    contents_widget->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    contents_widget->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // Parented to the view, setItemDelegate() doesn't take ownership
    contents_widget->setItemDelegate(new ListViewDelegate(contents_widget));

    contents_widget->setDropIndicatorShown(true);
    contents_widget->setDragDropMode(QAbstractItemView::DropOnly);
    contents_widget->setDefaultDropAction(Qt::CopyAction);

    contents_widget->installEventFilter(this);

    contents_widget->setModel(APPLICATION->icons());

    // NOTE: ResetRole forces the button to be on the left, while the OK/Cancel
    // ones are on the right. We win.
    auto* add_button =
        button_box->addButton(tr("Add Icon"), QDialogButtonBox::ResetRole);
    auto* remove_button =
        button_box->addButton(tr("Remove Icon"), QDialogButtonBox::ResetRole);

    connect(add_button, &QPushButton::clicked, this,
            &IconPickerDialog::addNewIcon);
    connect(remove_button, &QPushButton::clicked, this,
            &IconPickerDialog::removeSelectedIcon);

    connect(contents_widget, &QAbstractItemView::doubleClicked, this,
            &IconPickerDialog::activated);

    connect(contents_widget->selectionModel(),
            &QItemSelectionModel::selectionChanged, this,
            &IconPickerDialog::selectionChanged);

    auto* folder_button =
        button_box->addButton(tr("Open Folder"), QDialogButtonBox::ResetRole);
    connect(folder_button, &QPushButton::clicked, this,
            &IconPickerDialog::openFolder);
}

bool IconPickerDialog::eventFilter(QObject* object, QEvent* event)
{
    if (object != m_icon_view)
    {
        return QDialog::eventFilter(object, event);
    }
    if (event->type() != QEvent::KeyPress)
    {
        return QDialog::eventFilter(object, event);
    }
    const auto* key_event = static_cast<const QKeyEvent*>(event);
    switch (key_event->key())
    {
        case Qt::Key_Delete:
            removeSelectedIcon();
            return true;
        case Qt::Key_Plus:
            addNewIcon();
            return true;
        default:
            break;
    }
    return QDialog::eventFilter(object, event);
}

void IconPickerDialog::addNewIcon()
{
    //: The title of the select icons open file dialog
    const QString select_icons = tr("Select Icons");
    //: The type of icon files
    const QString filter = IconUtils::getIconFilter();
    const QStringList file_names = QFileDialog::getOpenFileNames(
        this, select_icons, QString(), tr("Icons %1").arg(filter));
    APPLICATION->icons()->installIcons(file_names);
}

void IconPickerDialog::removeSelectedIcon()
{
    APPLICATION->icons()->deleteIcon(selectedIconKey);
}

void IconPickerDialog::activated(QModelIndex index)
{
    selectedIconKey = index.data(Qt::UserRole).toString();
    accept();
}

void IconPickerDialog::selectionChanged(QItemSelection selected,
                                        QItemSelection /*deselected*/)
{
    const auto indexes = selected.indexes();
    if (indexes.isEmpty())
    {
        return;
    }

    const QString key = indexes.first().data(Qt::UserRole).toString();
    if (!key.isEmpty())
    {
        selectedIconKey = key;
    }
}

int IconPickerDialog::execWithSelection(const QString& selection)
{
    auto* list = APPLICATION->icons();
    auto* contents_widget = m_icon_view;
    selectedIconKey = selection;

    const int icon_index = list->getIconIndex(selection);
    const QModelIndex model_index = list->index(icon_index);
    contents_widget->selectionModel()->select(
        model_index,
        QItemSelectionModel::Current | QItemSelectionModel::Select);

    m_pending_scroll_index = model_index;
    QMetaObject::invokeMethod(this, &IconPickerDialog::delayedScroll,
                              Qt::QueuedConnection);
    return QDialog::exec();
}

void IconPickerDialog::delayedScroll()
{
    if (!m_pending_scroll_index.isValid())
    {
        return;
    }
    m_icon_view->scrollTo(m_pending_scroll_index);
    m_pending_scroll_index = QPersistentModelIndex();
}

void IconPickerDialog::openFolder()
{
    DesktopServices::openPath(APPLICATION->icons()->getDirectory(), true);
}

#include "moc_IconPickerDialog.cpp"
