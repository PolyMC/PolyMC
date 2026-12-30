#include "MessageLevel.h"

using namespace Qt::StringLiterals;

MessageLevel::Enum MessageLevel::getLevel(QStringView name) noexcept
{
    const QStringView trimmed = name.trimmed();
    if (trimmed.compare("Launcher"_L1, Qt::CaseInsensitive) == 0)
    {
        return MessageLevel::Launcher;
    }
    if (trimmed.compare("Trace"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("Debug"_L1, Qt::CaseInsensitive) == 0)
    {
        return MessageLevel::Debug;
    }
    if (trimmed.compare("Info"_L1, Qt::CaseInsensitive) == 0)
    {
        return MessageLevel::Info;
    }
    if (trimmed.compare("Message"_L1, Qt::CaseInsensitive) == 0)
    {
        return MessageLevel::Message;
    }
    if (trimmed.compare("Warn"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("Warning"_L1, Qt::CaseInsensitive) == 0)
    {
        return MessageLevel::Warning;
    }
    if (trimmed.compare("Error"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("Critical"_L1, Qt::CaseInsensitive) == 0)
    {
        return MessageLevel::Error;
    }
    if (trimmed.compare("Fatal"_L1, Qt::CaseInsensitive) == 0)
    {
        return MessageLevel::Fatal;
        // Skip PrePost, it's not exposed to !![]!
        // Also skip StdErr and StdOut
    }
    return MessageLevel::Unknown;
}

MessageLevel::Enum MessageLevel::fromLine(QString& line) noexcept
{
    // Level prefix
    if (!line.startsWith("!!["_L1))
    {
        return MessageLevel::Unknown;
    }
    const qsizetype endmark = line.indexOf("]!"_L1, 3);
    if (endmark != -1)
    {
        const auto level = getLevel(QStringView(line).sliced(3, endmark - 3));
        if (level != MessageLevel::Unknown)
        {
            line = line.sliced(endmark + 2);
        }
        return level;
    }
    return MessageLevel::Unknown;
}
