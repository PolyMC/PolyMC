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
 */

#include "GtnhPack.h"

#include <QJsonArray>
#include <QObject>
#include <QStringList>

using namespace Qt::StringLiterals;

namespace Gtnh
{

QString Download::javaLabel() const
{
    if (max_java == min_java)
    {
        return QObject::tr("Java %1").arg(min_java);
    }
    if (max_java > 0)
    {
        return QObject::tr("Java %1-%2").arg(min_java).arg(max_java);
    }
    return QObject::tr("Java %1+").arg(min_java);
}

Channel channelFor(const Meta::VersionPtr& version)
{
    const QString type = version->type();
    if (type == "release"_L1)
    {
        return Channel::Release;
    }
    if (type == "nightly"_L1)
    {
        return Channel::Nightly;
    }
    return Channel::Beta;
}

QString channelLabel(Channel channel)
{
    switch (channel)
    {
        case Channel::Release:
            return QObject::tr("Stable release");
        case Channel::Beta:
            return QObject::tr("Beta release");
        case Channel::Nightly:
            return QObject::tr("Nightly build");
    }
    return {};
}

QString versionLabel(const Meta::VersionPtr& version)
{
    switch (channelFor(version))
    {
        case Channel::Release:
            return version->version();
        case Channel::Beta:
            return QObject::tr("%1 (Beta)").arg(version->version());
        case Channel::Nightly:
            return QObject::tr("%1 (Nightly)").arg(version->version());
    }
    return version->version();
}

bool newerVersion(const Meta::VersionPtr& left, const Meta::VersionPtr& right)
{
    if (left->rawTime() != right->rawTime())
    {
        return left->rawTime() > right->rawTime();
    }
    return left->version() > right->version();
}

QVector<Download> parseDownloads(const QJsonObject& modpack)
{
    QVector<Download> downloads;
    const auto entries = modpack.value("downloads"_L1).toArray();
    downloads.reserve(entries.size());
    for (const auto& value : entries)
    {
        const auto obj = value.toObject();
        const QString url = obj.value("url"_L1).toString();
        if (url.isEmpty())
        {
            continue;
        }
        downloads.append({url, obj.value("minJavaMajor"_L1).toInt(),
                          obj.value("maxJavaMajor"_L1).toInt()});
    }
    return downloads;
}

Download pickDownload(const QVector<Download>& downloads, int preferred_java)
{
    if (downloads.isEmpty())
    {
        return {};
    }
    if (preferred_java > 0)
    {
        for (const auto& download : downloads)
        {
            if (download.min_java == preferred_java)
            {
                return download;
            }
        }
    }
    return downloads.first();
}

QString formatInfoHtml(const Meta::VersionPtr& version,
                       const QJsonObject& modpack, const QString& package_note)
{
    QStringList info;
    if (!package_note.isEmpty())
    {
        info.append(package_note.toHtmlEscaped());
    }
    if (const QString desc = modpack.value("description"_L1).toString();
        !desc.isEmpty())
    {
        info.append(desc.toHtmlEscaped());
    }
    if (const QString url = modpack.value("url"_L1).toString(); !url.isEmpty())
    {
        const QString link_text = channelFor(version) == Channel::Nightly
                                      ? QObject::tr("View this build on GitHub")
                                      : QObject::tr("View the changelog");
        info.append(
            u"<a href=\"%1\">%2</a>"_s.arg(url.toHtmlEscaped(), link_text));
    }
    return info.join(u"<br>"_s);
}

}  // namespace Gtnh
