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

#include "NewsEntry.h"

#include <QDomNodeList>

using namespace Qt::StringLiterals;

NewsEntry::NewsEntry()
{
    this->title = tr("Untitled");
    this->content = tr("No content.");
    this->link = u""_s;
}

NewsEntry::NewsEntry(const QString& title, const QString& content,
                     const QString& link)
{
    this->title = title;
    this->content = content;
    this->link = link;
}

/*!
 * Gets the text content of the given child element as a QVariant.
 */
inline QString childValue(const QDomElement& element, const QString& childName,
                          QString defaultVal = u""_s)
{
    QDomNodeList nodes = element.elementsByTagName(childName);
    if (nodes.count() > 0)
    {
        QDomElement textElement = nodes.at(0).toElement();
        return textElement.text();
    }
    else
    {
        return defaultVal;
    }
}

bool NewsEntry::fromXmlElement(const QDomElement& element, NewsEntry* entry,
                               QString* /*errorMsg*/)
{
    QString title = childValue(element, u"title"_s, tr("Untitled"));
    QString content = childValue(element, u"content"_s, tr("No content."));
    QString link = childValue(element, u"id"_s);

    entry->title = title;
    entry->content = content;
    entry->link = link;
    return true;
}
