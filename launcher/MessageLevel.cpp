#include "MessageLevel.h"

using namespace Qt::StringLiterals;

MessageLevel::Enum MessageLevel::getLevel(QStringView name) noexcept
{
    if (name == "Launcher"_L1)
    {
        return MessageLevel::Launcher;
    }
    if (name == "Debug"_L1)
    {
        return MessageLevel::Debug;
    }
    if (name == "Info"_L1)
    {
        return MessageLevel::Info;
    }
    if (name == "Message"_L1)
    {
        return MessageLevel::Message;
    }
    if (name == "Warning"_L1)
    {
        return MessageLevel::Warning;
    }
    if (name == "Error"_L1)
    {
        return MessageLevel::Error;
    }
    if (name == "Fatal"_L1)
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
