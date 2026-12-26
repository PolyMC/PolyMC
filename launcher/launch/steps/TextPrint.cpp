#include "TextPrint.h"

using namespace Qt::StringLiterals;

TextPrint::TextPrint(LaunchTask* parent, const QStringList& lines,
                     MessageLevel::Enum level)
    : LaunchStep(parent)
{
    m_lines = lines;
    m_level = level;
}
TextPrint::TextPrint(LaunchTask* parent, const QString& line,
                     MessageLevel::Enum level)
    : LaunchStep(parent)
{
    m_lines.append(line);
    m_level = level;
}

void TextPrint::executeTask()
{
    Q_EMIT logLines(m_lines, m_level);
    emitSucceeded();
}

bool TextPrint::canAbort() const
{
    return true;
}

bool TextPrint::abort()
{
    emitFailed(u"Aborted."_s);
    return true;
}

#include "moc_TextPrint.cpp"
