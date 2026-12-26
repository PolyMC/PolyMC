#include "MessageLevel.h"

namespace
{
MessageLevel::Enum getLevelView(QStringView name)
{
    if (name == QLatin1String("Launcher"))
    {
        return MessageLevel::Launcher;
    }
    else if (name == QLatin1String("Debug"))
    {
        return MessageLevel::Debug;
    }
    else if (name == QLatin1String("Info"))
    {
        return MessageLevel::Info;
    }
    else if (name == QLatin1String("Message"))
    {
        return MessageLevel::Message;
    }
    else if (name == QLatin1String("Warning"))
    {
        return MessageLevel::Warning;
    }
    else if (name == QLatin1String("Error"))
    {
        return MessageLevel::Error;
    }
    else if (name == QLatin1String("Fatal"))
    {
        return MessageLevel::Fatal;
        // Skip PrePost, it's not exposed to !![]!
        // Also skip StdErr and StdOut
    }
    else
    {
        return MessageLevel::Unknown;
    }
}
}  // namespace

MessageLevel::Enum MessageLevel::getLevel(const QString& name) noexcept
{
    return getLevelView(name);
}

MessageLevel::Enum MessageLevel::fromLine(QString& line) noexcept
{
    // Level prefix
    if (!line.startsWith(QLatin1String("!![")))
    {
        return MessageLevel::Unknown;
    }
    const qsizetype endmark = line.indexOf(QLatin1String("]!"), 3);
    if (endmark != -1)
    {
        const auto level =
            getLevelView(QStringView(line).sliced(3, endmark - 3));
        if (level != MessageLevel::Unknown)
        {
            line = line.mid(endmark + 2);
        }
        return level;
    }
    return MessageLevel::Unknown;
}
