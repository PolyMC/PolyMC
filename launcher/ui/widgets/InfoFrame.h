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

#include <QFrame>
#include <QString>
#include <QPixmap>

#include "minecraft/mod/Mod.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/ResourcePack.h"
#include "minecraft/mod/TexturePack.h"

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

    void updateWithMod(const Mod& mod);
    void updateWithResource(const Resource& resource);
    void updateWithResourcePack(ResourcePack& pack);
    void updateWithTexturePack(TexturePack& pack);

    static QString renderColorCodes(const QString& input);

public Q_SLOTS:
    void descriptionEllipsisHandler(QString link);
    void boxClosed(int result);

private:
    void updateHiddenState();
    void setColorCodedDescription(const QString& text);

private:
    Ui::InfoFrame* ui;
    QString m_description;
    bool m_descriptionIsHtml = false;
    class QMessageBox* m_current_box = nullptr;
};
