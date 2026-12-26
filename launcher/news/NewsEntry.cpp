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

namespace
{
/*!
 * Gets the text content of the given child element as a QString.
 */
QString childValue(const QDomElement& element, const QString& name,
                   const QString& fallback = u""_s)
{
    const QDomNodeList nodes = element.elementsByTagName(name);
    if (nodes.count() > 0)
    {
        const QDomElement text_element = nodes.at(0).toElement();
        return text_element.text();
    }
    return fallback;
}
}  // namespace

bool NewsEntry::fromXmlElement(const QDomElement& element, NewsEntry* entry,
                               QString* /*error*/)
{
    entry->title = childValue(element, u"title"_s, tr("Untitled"));
    entry->content = childValue(element, u"content"_s, tr("No content."));
    entry->link = childValue(element, u"id"_s);
    return true;
}
