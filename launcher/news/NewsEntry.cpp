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

#include <QXmlStreamReader>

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

bool NewsEntry::fromXmlStream(QXmlStreamReader& reader, NewsEntry& entry)
{
    bool has_title = false;
    bool has_content = false;
    bool has_id = false;
    int depth = 1;

    while (depth > 0 && !reader.atEnd())
    {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::StartElement)
        {
            if (depth == 1 && !has_title && reader.name() == "title"_L1)
            {
                entry.title = reader.readElementText(
                    QXmlStreamReader::IncludeChildElements);
                has_title = true;
            }
            else if (depth == 1 && !has_content &&
                     reader.name() == "content"_L1)
            {
                entry.content = reader.readElementText(
                    QXmlStreamReader::IncludeChildElements);
                has_content = true;
            }
            else if (depth == 1 && !has_id && reader.name() == "id"_L1)
            {
                entry.link = reader.readElementText(
                    QXmlStreamReader::IncludeChildElements);
                has_id = true;
            }
            else
            {
                ++depth;
            }
        }
        else if (token == QXmlStreamReader::EndElement)
        {
            --depth;
        }
    }

    return !reader.hasError();
}
