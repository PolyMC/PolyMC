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

#include <QList>
#include <QObject>
#include <QProcessEnvironment>
#include <QString>
#include <QStringView>

#include "JavaInstall.h"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

QString stripVariableEntries(const QString& name, const QString& target,
                             QStringView remove);
QProcessEnvironment CleanEnviroment();

class JavaUtils : public QObject
{
    Q_OBJECT
public:
    JavaUtils();

    JavaInstallPtr MakeJavaPtr(
        const QString& path, const QString& id = QStringLiteral("unknown"),
        const QString& arch = QStringLiteral("unknown")) const;
    QList<QString> FindJavaPaths() const;
    JavaInstallPtr GetDefaultJava() const;

#ifdef Q_OS_WIN
    QList<JavaInstallPtr> FindJavaFromRegistryKey(
        DWORD type, const QString& key, const QString& value,
        const QString& suffix = QStringLiteral("")) const;
#endif

    static QString getJavaCheckPath();
};
