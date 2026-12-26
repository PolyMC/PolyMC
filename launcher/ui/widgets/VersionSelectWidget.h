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

#include <QCheckBox>
#include <QModelIndex>
#include <QPointer>
#include <QString>
#include <QWidget>
#include "BaseVersion.h"
#include "BaseVersionList.h"
#include "VersionListView.h"
#include "tasks/Task.h"

class VersionProxyModel;
class VersionListView;
class QVBoxLayout;
class QProgressBar;

class VersionSelectWidget : public QWidget
{
    Q_OBJECT
public:
    explicit VersionSelectWidget(QWidget* parent = nullptr);
    ~VersionSelectWidget();

    //! loads the list if needed.
    void initialize(BaseVersionList* list, bool java = false);

    //! Starts a task that loads the list.
    void loadList();

    bool hasVersions() const;
    BaseVersionPtr selectedVersion() const;
    void selectRecommended();
    void selectCurrent();

    void setCurrentVersion(const QString& version);
    void setFuzzyFilter(BaseVersionList::ModelRoles role,
                        const QString& filter);
    void setExactFilter(BaseVersionList::ModelRoles role,
                        const QString& filter);
    void setRegexpFilter(BaseVersionList::ModelRoles role,
                         const QString& filter);
    void setEmptyString(const QString& text);
    void setEmptyErrorString(const QString& text);
    void setEmptyMode(VersionListView::EmptyMode mode);
    void setResizeOn(int column);

    void retranslate();

Q_SIGNALS:
    void selectedVersionChanged(BaseVersionPtr version);

protected:
    void closeEvent(QCloseEvent* event) override;

private Q_SLOTS:
    void onTaskSucceeded();
    void onTaskFailed(const QString& reason);
    void changeProgress(qint64 current, qint64 total);
    void currentRowChanged(const QModelIndex& current, const QModelIndex&);
    void updateSymlinkSetting();

private:
    void preselect();

private:
    QString m_currentVersion;
    bool m_isJava = false;
    BaseVersionList* m_vlist = nullptr;
    VersionProxyModel* m_proxyModel = nullptr;
    int resizeOnColumn = 0;
    QPointer<Task> loadTask;
    bool preselectedAlready = false;

private:
    QVBoxLayout* verticalLayout = nullptr;
    VersionListView* listView = nullptr;
    QCheckBox* ignoreDuplicates = nullptr;
    QProgressBar* sneakyProgressBar = nullptr;
};
