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

#pragma once

#include <QColor>
#include <QToolButton>
#include <QIcon>
#include <QString>
#include <QSize>

class QLabel;
class QPaintEvent;

class LabeledToolButton : public QToolButton
{
    Q_OBJECT

    QLabel* m_label;
    QIcon m_icon;
    QColor m_accent_color;

public:
    LabeledToolButton(QWidget* parent = nullptr);

    QString text() const;
    void setText(const QString& text);
    void setIcon(QIcon icon);
    void setAccentColor(const QColor& color);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void resetIcon();
};
