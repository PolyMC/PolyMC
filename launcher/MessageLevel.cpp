#include "MessageLevel.h"

namespace
{
MessageLevel::Enum getLevelView(QStringView levelName)
{
    if (levelName == QLatin1String("Launcher"))
    {
        return MessageLevel::Launcher;
    }
    else if (levelName == QLatin1String("Debug"))
    {
        return MessageLevel::Debug;
    }
    else if (levelName == QLatin1String("Info"))
    {
        return MessageLevel::Info;
    }
    else if (levelName == QLatin1String("Message"))
    {
        return MessageLevel::Message;
    }
    else if (levelName == QLatin1String("Warning"))
    {
        return MessageLevel::Warning;
    }
    else if (levelName == QLatin1String("Error"))
    {
        return MessageLevel::Error;
    }
    else if (levelName == QLatin1String("Fatal"))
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

MessageLevel::Enum MessageLevel::getLevel(const QString& levelName)
{
    return getLevelView(levelName);
}

MessageLevel::Enum MessageLevel::fromLine(QString& line)
{
    // Level prefix
    if (!line.startsWith(QLatin1String("!![")))
    {
        return MessageLevel::Unknown;
    }
    const qsizetype endmark = line.indexOf(QLatin1String("]!"), 3);
    if (endmark != -1)
    {
        auto level = getLevelView(QStringView(line).sliced(3, endmark - 3));
        if (level != MessageLevel::Unknown)
        {
            line = line.mid(endmark + 2);
        }
        return level;
    }
    return MessageLevel::Unknown;
}
