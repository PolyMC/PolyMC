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

#include <memory>
#include <QFrame>
#include <QPixmap>
#include <QString>

class Resource;

namespace Ui
{
class InfoFrame;
}

class InfoFrame : public QFrame
{
    Q_OBJECT

public:
    InfoFrame(QWidget* parent = nullptr);
    ~InfoFrame() override;

    void setName(const QString& text = {});
    void setDescription(const QString& text = {});
    void setImage(QPixmap image = {});

    void clear();

    void updateWithResource(Resource* resource);

    static QString renderColorCodes(const QString& input);

public Q_SLOTS:
    void descriptionEllipsisHandler(QString link);
    void boxClosed(int result);

private:
    void updateHiddenState();
    void setDescriptionImpl(const QString& text, bool colorcoded);

private:
    std::unique_ptr<Ui::InfoFrame> ui;
    QString m_description;
    bool m_descriptionIsHtml = false;
    class QMessageBox* m_current_box = nullptr;
};
