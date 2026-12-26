// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
 *  Copyright (c) 2022 Lenny McLennington <lenny@sneed.church>
 *  Copyright (c) 2022 jdp_ (https://github.com/jdpatdiscord)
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
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#pragma once

#include <QList>
#include <QStringList>
#include <QWidget>
#include <QValidator>
#include <QRegularExpression>
#include <QRegularExpressionValidator>

#include <algorithm>

#include "modplatform/modrinth/ModrinthSource.h"
#include "ui/pages/BasePage.h"
#include <Application.h>

namespace Ui
{
class APIPage;
}

class TrimmedRegExValidator : public QRegularExpressionValidator
{
    using QRegularExpressionValidator::QRegularExpressionValidator;

    virtual QValidator::State validate(QString& input, int& npos) const override
    {
        int leading = 0;
        while (leading < input.size() && input.at(leading).isSpace())
        {
            ++leading;
        }
        input = input.trimmed();
        npos = std::clamp(npos - leading, 0, static_cast<int>(input.size()));
        return QRegularExpressionValidator::validate(input, npos);
    }
};

class APIPage : public QWidget, public BasePage
{
    Q_OBJECT

public:
    explicit APIPage(QWidget* parent = nullptr);
    ~APIPage();

    QString displayName() const override
    {
        return tr("APIs");
    }
    QIcon icon() const override
    {
        return APPLICATION->getThemedIcon(QStringLiteral("worlds"));
    }
    QString id() const override
    {
        return QStringLiteral("apis");
    }
    QString helpPage() const override
    {
        return QStringLiteral("APIs");
    }
    virtual bool apply() override;
    void retranslate() override;

private:
    int baseURLPasteType;
    void resetBaseURLNote();
    void updateBaseURLNote(int index);
    void updateBaseURLPlaceholder(int index);
    void loadSettings();
    void applySettings();
    void fetchKeyButtonPressed();

    void loadModrinthSources();
    void refreshModrinthSources();
    void applyModrinthSources();
    void addModrinthSource();
    void editModrinthSource();
    void removeModrinthSource();
    // The API URLs of the sources but the one in this row
    QStringList otherModrinthApiUrls(int row) const;

private:
    Ui::APIPage* ui;

    // Edited here, saved when the settings are
    QList<Modrinth::Source> m_modrinth_sources;
};
