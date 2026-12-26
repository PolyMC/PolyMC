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

#include <QCoreApplication>
#include <QString>

class QXmlStreamReader;

class NewsEntry
{
    Q_DECLARE_TR_FUNCTIONS(NewsEntry)

public:
    /*!
     * Constructs an empty news entry.
     */
    NewsEntry();

    /*!
     * Constructs a new news entry.
     * Note that content may contain HTML.
     */
    NewsEntry(const QString& title, const QString& content,
              const QString& link);

    /*!
     * Reads a news entry starting from an open <entry> element in the given XML
     * stream reader, consuming through its matching closing tag.
     */
    static bool fromXmlStream(QXmlStreamReader& reader, NewsEntry& entry);

    //! The post title.
    QString title;

    //! The post's content. May contain HTML.
    QString content;

    //! URL to the post.
    QString link;
};

Q_DECLARE_TYPEINFO(NewsEntry, Q_RELOCATABLE_TYPE);
