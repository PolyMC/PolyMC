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

#include <QDialog>
#include <QString>

#include "BaseVersion.h"
#include "BaseVersionList.h"

class QCloseEvent;
class QVBoxLayout;
class QHBoxLayout;
class QDialogButtonBox;
class VersionSelectWidget;
class QPushButton;

class VersionSelectDialog : public QDialog
{
    Q_OBJECT

public:
    explicit VersionSelectDialog(BaseVersionList* vlist, const QString& title,
                                 QWidget* parent = nullptr,
                                 bool cancelable = true);
    virtual ~VersionSelectDialog() {};

    int exec() override;

    BaseVersionPtr selectedVersion() const;

    void setCurrentVersion(const QString& version);
    void setFuzzyFilter(BaseVersionList::ModelRoles role,
                        const QString& filter);
    void setExactFilter(BaseVersionList::ModelRoles role,
                        const QString& filter);
    void setEmptyString(const QString& text);
    void setEmptyErrorString(const QString& text);
    void setResizeOn(int column);

public Q_SLOTS:
    void reject() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private Q_SLOTS:
    void refreshList();

private:
    void retranslate();

private:
    VersionSelectWidget* m_versionWidget = nullptr;
    QVBoxLayout* m_verticalLayout = nullptr;
    QHBoxLayout* m_horizontalLayout = nullptr;
    QPushButton* m_refreshButton = nullptr;
    QDialogButtonBox* m_buttonBox = nullptr;

    BaseVersionList* m_vlist = nullptr;

    int resizeOnColumn = -1;
    bool m_cancelable = true;
};
