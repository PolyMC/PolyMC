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
#include <memory>

class Task;
class SequentialTask;

namespace Ui
{
class ProgressDialog;
}

class ProgressDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ProgressDialog(QWidget* parent = nullptr);
    ~ProgressDialog();

    void updateSize(bool shrink = false);

    int execWithTask(Task* job);
    int execWithTask(std::unique_ptr<Task>&& job);
    int execWithTask(std::unique_ptr<Task>& job);

    void setSkipButton(bool present, const QString& label = QString());

    Task* getTask() const;

public Q_SLOTS:
    void onTaskStarted();
    void onTaskFailed(QString failure);
    void onTaskSucceeded();

    void changeStatus(const QString& status);
    void changeProgress(qint64 current, qint64 total);
    void changeProgressFormat(const QString& format);
    void changeDetails(const QString& details);

    void reject() override;

private Q_SLOTS:
    void on_skipButton_clicked(bool checked);
    void onAbortStatusChanged(bool abortable);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    bool handleImmediateResult(QDialog::DialogCode& result) const;
    void onTaskAborted();
    void updateDetailsLabel();

private:
    Ui::ProgressDialog* ui;

    Task* task = nullptr;

    bool m_is_multi_step = false;
    bool m_skip_present = false;
    int m_min_height = 0;
    QString m_details_text;
};
