// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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

#include <QRegularExpression>
#include <QString>
#include <QStringView>
#include "DefaultVariable.h"

struct GradleSpecifier
{
    GradleSpecifier() noexcept
    {
        m_valid = false;
    }
    GradleSpecifier(QStringView value)
    {
        operator=(value);
    }
    GradleSpecifier(const QString& value)
    {
        operator=(QStringView(value));
    }
    GradleSpecifier& operator=(const QString& value)
    {
        return operator=(QStringView(value));
    }
    GradleSpecifier& operator=(QStringView value)
    {
        /*
        org.gradle.test.classifiers : service : 1.0 : jdk15 @ jar
         0 "org.gradle.test.classifiers:service:1.0:jdk15@jar"
         1 "org.gradle.test.classifiers"
         2 "service"
         3 "1.0"
         4 "jdk15"
         5 "jar"
        */
        m_invalidValue.clear();
        m_groupId.clear();
        m_artifactId.clear();
        m_version.clear();
        m_classifier.clear();
        m_extension = DefaultVariable<QString>(QStringLiteral("jar"));

        static const QRegularExpression matcher(
            QRegularExpression::anchoredPattern(
                QStringLiteral("([^:@]+):([^:@]+):([^:@]+)"
                               "(?::([^:@]+))?"
                               "(?:@([^:@]+))?")));
        const QRegularExpressionMatch match = matcher.matchView(value);
        m_valid = match.hasMatch();
        if (!m_valid)
        {
            m_invalidValue = value.toString();
            return *this;
        }
        m_groupId = match.captured(1);
        m_artifactId = match.captured(2);
        m_version = match.captured(3);
        m_classifier = match.captured(4);
        if (match.lastCapturedIndex() >= 5)
        {
            m_extension = match.captured(5);
        }
        return *this;
    }
    QString serialize() const
    {
        if (!m_valid)
        {
            return m_invalidValue;
        }
        QString result = m_groupId + QStringLiteral(":") + m_artifactId + QStringLiteral(":") + m_version;
        if (!m_classifier.isEmpty())
        {
            result += QStringLiteral(":") + m_classifier;
        }
        if (m_extension.isExplicit())
        {
            result += QStringLiteral("@") + static_cast<const QString&>(m_extension);
        }
        return result;
    }
    QString getFileName() const
    {
        if (!m_valid)
        {
            return QString();
        }
        QString filename = m_artifactId + u'-' + m_version;
        if (!m_classifier.isEmpty())
        {
            filename += QStringLiteral("-") + m_classifier;
        }
        filename += QStringLiteral(".") + static_cast<const QString&>(m_extension);
        return filename;
    }
    QString toPath(QStringView filename = {}) const
    {
        if (!m_valid)
        {
            return QString();
        }
        const QString generated = filename.isEmpty() ? getFileName() : QString();
        const QStringView resolved =
            filename.isEmpty() ? QStringView(generated) : filename;
        QString path = m_groupId;
        path.replace(u'.', u'/');
        path += u'/' + m_artifactId + u'/' + m_version + u'/' + resolved;
        return path;
    }
    inline bool valid() const noexcept
    {
        return m_valid;
    }
    inline QString version() const noexcept
    {
        return m_version;
    }
    inline QString groupId() const noexcept
    {
        return m_groupId;
    }
    inline QString artifactId() const noexcept
    {
        return m_artifactId;
    }
    inline void setClassifier(const QString& classifier) noexcept
    {
        m_classifier = classifier;
    }
    inline QString classifier() const noexcept
    {
        return m_classifier;
    }
    inline QString extension() const noexcept
    {
        return m_extension;
    }
    inline QString artifactPrefix() const
    {
        return m_groupId + QStringLiteral(":") + m_artifactId;
    }
    bool matchName(const GradleSpecifier& other) const noexcept
    {
        return other.artifactId() == artifactId() &&
               other.groupId() == groupId() &&
               other.classifier() == classifier();
    }
    bool operator==(const GradleSpecifier& other) const noexcept
    {
        if (m_valid != other.m_valid)
        {
            return false;
        }
        if (!m_valid)
        {
            return m_invalidValue == other.m_invalidValue;
        }
        if (m_groupId != other.m_groupId)
        {
            return false;
        }
        if (m_artifactId != other.m_artifactId)
        {
            return false;
        }
        if (m_version != other.m_version)
        {
            return false;
        }
        if (m_classifier != other.m_classifier)
        {
            return false;
        }
        if (m_extension != other.m_extension)
        {
            return false;
        }
        return true;
    }

private:
    QString m_invalidValue;
    QString m_groupId;
    QString m_artifactId;
    QString m_version;
    QString m_classifier;
    DefaultVariable<QString> m_extension = DefaultVariable<QString>(QStringLiteral("jar"));
    bool m_valid = false;
};

Q_DECLARE_TYPEINFO(GradleSpecifier, Q_RELOCATABLE_TYPE);
