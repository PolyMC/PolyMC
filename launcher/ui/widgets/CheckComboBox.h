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

#pragma once

#include <QAbstractItemModel>
#include <QComboBox>
#include <QString>
#include <QStringList>

class CheckComboBox : public QComboBox
{
    Q_OBJECT

public:
    explicit CheckComboBox(QWidget* parent = nullptr);
    ~CheckComboBox() override = default;

    void hidePopup() override;

    QString defaultText() const;
    void setDefaultText(const QString& text);

    Qt::CheckState itemCheckState(int index) const;
    void setItemCheckState(int index, Qt::CheckState state);

    QString separator() const;
    void setSeparator(const QString& separator);

    QStringList checkedItems() const;

    void setSourceModel(QAbstractItemModel* model);

public Q_SLOTS:
    void setCheckedItems(const QStringList& items);

Q_SIGNALS:
    void checkedItemsChanged(const QStringList& items);

protected:
    void paintEvent(QPaintEvent* event) override;

private Q_SLOTS:
    void emitCheckedItemsChanged();
    void toggleCheckState(int index);

private:
    bool eventFilter(QObject* receiver, QEvent* event) override;

    QString m_default_text;
    QString m_separator;
    bool m_container_mouse_press = false;
};
