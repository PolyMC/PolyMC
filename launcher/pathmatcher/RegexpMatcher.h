#pragma once
#include "IPathMatcher.h"
#include <QRegularExpression>
#include <QStringView>

class RegexpMatcher : public IPathMatcher
{
public:
    virtual ~RegexpMatcher() {};
    RegexpMatcher(const QString& regexp)
    {
        m_regexp.setPattern(regexp);
        m_onlyFilenamePart = !regexp.contains(u'/');
    }

    RegexpMatcher& caseSensitive(bool cs = true)
    {
        if (!cs)
        {
            m_regexp.setPatternOptions(
                QRegularExpression::CaseInsensitiveOption);
        }
        else
        {
            m_regexp.setPatternOptions(QRegularExpression::NoPatternOption);
        }
        return *this;
    }

    virtual bool matches(const QString& string) const override
    {
        if (m_onlyFilenamePart)
        {
            auto slash = string.lastIndexOf(u'/');
            if (slash != -1)
            {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
                return m_regexp.matchView(QStringView(string).sliced(slash + 1))
                    .hasMatch();
#else
                return m_regexp.match(QStringView(string).sliced(slash + 1))
                    .hasMatch();
#endif
            }
        }
        return m_regexp.match(string).hasMatch();
    }
    QRegularExpression m_regexp;
    bool m_onlyFilenamePart = false;
};
