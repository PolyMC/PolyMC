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

#include "ui/pages/BasePage.h"
#include <QCoreApplication>
#include <QList>
#include <QString>
#include <utility>

class BasePageProvider
{
public:
    virtual ~BasePageProvider() = default;
    virtual QList<BasePage*> getPages() = 0;
    virtual QString dialogTitle() = 0;
};

class GenericPageProvider : public BasePageProvider
{
    using PageCreator = BasePage* (*)();

public:
    explicit GenericPageProvider(const QString& title) : m_dialogTitle(title)
    {
    }
    GenericPageProvider(const char* context, const char* titlekey)
        : m_title_context(context), m_title_key(titlekey)
    {
    }
    ~GenericPageProvider() override = default;

    QList<BasePage*> getPages() override
    {
        QList<BasePage*> pages;
        for (PageCreator creator : std::as_const(m_creators))
        {
            pages.append(creator());
        }
        return pages;
    }
    QString dialogTitle() override
    {
        if (m_title_context && m_title_key)
        {
            return QCoreApplication::translate(m_title_context, m_title_key);
        }
        return m_dialogTitle;
    }

    void setDialogTitle(const QString& title)
    {
        m_title_context = nullptr;
        m_title_key = nullptr;
        m_dialogTitle = title;
    }
    void addPageCreator(PageCreator page)
    {
        m_creators.append(page);
    }

    template <typename PageClass>
    void addPage()
    {
        addPageCreator(&GenericPageProvider::createPage<PageClass>);
    }

private:
    template <typename PageClass>
    static BasePage* createPage()
    {
        return new PageClass();
    }

    QList<PageCreator> m_creators;
    QString m_dialogTitle;
    const char* m_title_context = nullptr;
    const char* m_title_key = nullptr;
};
