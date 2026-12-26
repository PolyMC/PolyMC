#pragma once

#include <QString>
#include <QStringView>

/**
 * @brief the MessageLevel Enum
 * defines what level a log message is
 */
namespace MessageLevel
{
enum Enum
{
    Unknown,  /**< No idea what this is or where it came from */
    StdOut,   /**< Undetermined stderr messages */
    StdErr,   /**< Undetermined stdout messages */
    Launcher, /**< Launcher Messages */
    Debug,    /**< Debug Messages */
    Info,     /**< Info Messages */
    Message,  /**< Standard Messages */
    Warning,  /**< Warnings */
    Error,    /**< Errors */
    Fatal,    /**< Fatal Errors */
};
MessageLevel::Enum getLevel(QStringView name) noexcept;

/* Get message level from a line. Line is modified if it was successful. */
MessageLevel::Enum fromLine(QString& line) noexcept;
}  // namespace MessageLevel
