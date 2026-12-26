// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Prism Launcher - Minecraft Launcher
 *      Copyright (c) 2023 Trial97 <alexandru.tripon97@gmail.com>
 */

#include "CheckComboBox.h"

#include <QAbstractItemView>
#include <QEvent>
#include <QIdentityProxyModel>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QStyleOptionComboBox>
#include <QStylePainter>

using namespace Qt::StringLiterals;

namespace
{

class CheckComboModel : public QIdentityProxyModel
{
    Q_OBJECT

public:
    explicit CheckComboModel(QObject* parent = nullptr)
        : QIdentityProxyModel(parent)
    {
    }

    Qt::ItemFlags flags(const QModelIndex& index) const override
    {
        return QIdentityProxyModel::flags(index) | Qt::ItemIsUserCheckable;
    }

    QVariant data(const QModelIndex& index,
                  int role = Qt::DisplayRole) const override
    {
        if (role == Qt::CheckStateRole)
        {
            const auto text =
                QIdentityProxyModel::data(index, Qt::DisplayRole).toString();
            return m_checked.contains(text) ? Qt::Checked : Qt::Unchecked;
        }
        if (role == Qt::DisplayRole)
        {
            return QIdentityProxyModel::data(index, Qt::DisplayRole);
        }
        return {};
    }

    bool setData(const QModelIndex& index, const QVariant& value,
                 int role = Qt::EditRole) override
    {
        if (role == Qt::CheckStateRole)
        {
            const auto text =
                QIdentityProxyModel::data(index, Qt::DisplayRole).toString();
            const auto state = static_cast<Qt::CheckState>(value.toInt());
            if (state == Qt::Checked)
            {
                if (!m_checked.contains(text))
                {
                    m_checked.push_back(text);
                }
            }
            else
            {
                m_checked.removeOne(text);
            }
            Q_EMIT dataChanged(index, index, {Qt::CheckStateRole});
            Q_EMIT checkStateChanged();
            return true;
        }
        return QIdentityProxyModel::setData(index, value, role);
    }

    void setChecked(const QStringList& items)
    {
        QStringList unique_items;
        unique_items.reserve(items.size());
        for (const auto& item : items)
        {
            if (!item.isEmpty() && !unique_items.contains(item))
            {
                unique_items.append(item);
            }
        }
        if (m_checked == unique_items)
        {
            return;
        }
        m_checked = std::move(unique_items);
        const int rows = rowCount();
        if (rows > 0)
        {
            Q_EMIT dataChanged(index(0, 0), index(rows - 1, 0),
                               {Qt::CheckStateRole});
        }
        Q_EMIT checkStateChanged();
    }

    QStringList getChecked() const
    {
        return m_checked;
    }

Q_SIGNALS:
    void checkStateChanged();

private:
    QStringList m_checked;
};

}  // namespace

CheckComboBox::CheckComboBox(QWidget* parent)
    : QComboBox(parent), m_separator(u", "_s)
{
    view()->installEventFilter(this);
    view()->window()->installEventFilter(this);
    view()->viewport()->installEventFilter(this);
    this->installEventFilter(this);

    connect(this, &QComboBox::activated, this,
            &CheckComboBox::toggleCheckState);
}

void CheckComboBox::setSourceModel(QAbstractItemModel* model)
{
    auto* proxy = new CheckComboModel(this);
    proxy->setSourceModel(model);
    if (auto* previous = this->model())
    {
        previous->disconnect(this);
    }
    QComboBox::setModel(proxy);
    connect(proxy, &CheckComboModel::checkStateChanged, this,
            &CheckComboBox::emitCheckedItemsChanged);
    connect(proxy, &CheckComboModel::rowsInserted, this,
            &CheckComboBox::emitCheckedItemsChanged);
    connect(proxy, &CheckComboModel::rowsRemoved, this,
            &CheckComboBox::emitCheckedItemsChanged);
}

void CheckComboBox::hidePopup()
{
    if (!m_container_mouse_press)
    {
        QComboBox::hidePopup();
    }
}

void CheckComboBox::emitCheckedItemsChanged()
{
    update();
    Q_EMIT checkedItemsChanged(checkedItems());
}

QString CheckComboBox::defaultText() const
{
    return m_default_text;
}

void CheckComboBox::setDefaultText(const QString& text)
{
    m_default_text = text;
    update();
}

QString CheckComboBox::separator() const
{
    return m_separator;
}

void CheckComboBox::setSeparator(const QString& separator)
{
    m_separator = separator;
    update();
}

bool CheckComboBox::eventFilter(QObject* receiver, QEvent* event)
{
    switch (event->type())
    {
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
        {
            auto* key_event = static_cast<QKeyEvent*>(event);
            if (receiver == this && (key_event->key() == Qt::Key_Up ||
                                     key_event->key() == Qt::Key_Down))
            {
                showPopup();
                return true;
            }
            if (key_event->key() == Qt::Key_Enter ||
                key_event->key() == Qt::Key_Return ||
                key_event->key() == Qt::Key_Escape)
            {
                QComboBox::hidePopup();
                return key_event->key() != Qt::Key_Escape;
            }
            break;
        }
        case QEvent::MouseButtonPress:
        {
            auto* mouse_event = static_cast<QMouseEvent*>(event);
            m_container_mouse_press =
                mouse_event != nullptr &&
                view()->indexAt(mouse_event->pos()).isValid() &&
                view()->rect().contains(mouse_event->pos());
            break;
        }
        case QEvent::Wheel:
            return receiver == this;
        default:
            break;
    }
    return false;
}

void CheckComboBox::toggleCheckState(int index)
{
    const QVariant value = itemData(index, Qt::CheckStateRole);
    if (value.isValid())
    {
        const auto state = static_cast<Qt::CheckState>(value.toInt());
        setItemCheckState(
            index, state == Qt::Unchecked ? Qt::Checked : Qt::Unchecked);
    }
}

Qt::CheckState CheckComboBox::itemCheckState(int index) const
{
    return static_cast<Qt::CheckState>(
        itemData(index, Qt::CheckStateRole).toInt());
}

void CheckComboBox::setItemCheckState(int index, Qt::CheckState state)
{
    setItemData(index, state, Qt::CheckStateRole);
}

QStringList CheckComboBox::checkedItems() const
{
    if (const auto* check_model = qobject_cast<CheckComboModel*>(model()))
    {
        return check_model->getChecked();
    }
    return {};
}

void CheckComboBox::setCheckedItems(const QStringList& items)
{
    if (auto* check_model = qobject_cast<CheckComboModel*>(model()))
    {
        check_model->setChecked(items);
    }
}

void CheckComboBox::paintEvent(QPaintEvent* /*event*/)
{
    QStylePainter painter(this);
    painter.setPen(palette().color(QPalette::Text));

    QStyleOptionComboBox opt;
    initStyleOption(&opt);
    const QStringList items = checkedItems();
    opt.currentText = items.isEmpty() ? defaultText() : items.join(separator());
    painter.drawComplexControl(QStyle::CC_ComboBox, opt);
    painter.drawControl(QStyle::CE_ComboBoxLabel, opt);
}

#include "CheckComboBox.moc"

#include "moc_CheckComboBox.cpp"
