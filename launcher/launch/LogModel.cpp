#include "LogModel.h"
#include "MinMax.h"

#include <utility>

LogModel::LogModel(QObject* parent) : QAbstractListModel(parent)
{
}

int LogModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid())
    {
        return 0;
    }

    return m_numLines;
}

QVariant LogModel::data(const QModelIndex& index, int role) const
{
    if (index.row() < 0 || index.row() >= m_numLines)
    {
        return QVariant();
    }

    const int row = index.row();
    const int content_size = static_cast<int>(m_content.size());
    const int real_row = (row + m_firstLine) % content_size;
    if (role == Qt::DisplayRole || role == Qt::EditRole)
    {
        return m_content[real_row].line;
    }
    if (role == LevelRole)
    {
        return m_content[real_row].level;
    }

    return QVariant();
}

void LogModel::append(MessageLevel::Enum level, QString line)
{
    if (m_suspended)
    {
        return;
    }
    // overflow
    if (m_numLines == m_maxLines)
    {
        if (m_stopOnOverflow)
        {
            // nothing more to do, the buffer is full
            return;
        }
        beginRemoveRows(QModelIndex(), 0, 0);
        m_content[m_firstLine].line.clear();
        m_firstLine = (m_firstLine + 1) % m_maxLines;
        m_numLines--;
        endRemoveRows();
    }
    else if (m_numLines == m_maxLines - 1 && m_stopOnOverflow)
    {
        level = MessageLevel::Fatal;
        line = m_overflowMessage;
    }
    beginInsertRows(QModelIndex(), m_numLines, m_numLines);
    if (m_content.size() < m_maxLines)
    {
        const auto current_capacity = m_content.capacity();
        if (m_content.size() == current_capacity)
        {
            const qsizetype next_capacity =
                current_capacity > 0 ? current_capacity * 2 : 64;
            const qsizetype max_lines = m_maxLines;
            m_content.reserve(PMC_MIN(next_capacity, max_lines));
        }
        m_content.push_back({level, std::move(line)});
    }
    else
    {
        const int line_index = (m_firstLine + m_numLines) % m_maxLines;
        m_content[line_index].level = level;
        m_content[line_index].line = std::move(line);
    }
    m_numLines++;
    endInsertRows();
}

void LogModel::suspend(bool suspend)
{
    m_suspended = suspend;
}

bool LogModel::suspended() const
{
    return m_suspended;
}

void LogModel::clear()
{
    beginResetModel();
    m_content.clear();
    m_content.squeeze();
    m_firstLine = 0;
    m_numLines = 0;
    endResetModel();
}

QString LogModel::toPlainText() const
{
    if (m_numLines == 0)
    {
        return {};
    }
    const int content_size = static_cast<int>(m_content.size());
    qsizetype total_size = m_numLines;
    for (int i = 0; i < m_numLines; i++)
    {
        total_size += m_content[(m_firstLine + i) % content_size].line.size();
    }
    QString out;
    out.reserve(total_size);
    for (int i = 0; i < m_numLines; i++)
    {
        out.append(m_content[(m_firstLine + i) % content_size].line);
        out.append(u'\n');
    }
    return out;
}

void LogModel::setMaxLines(int limit)
{
    if (limit <= 0 || limit == m_maxLines)
    {
        return;
    }
    if (m_numLines == 0)
    {
        m_content.clear();
        m_content.squeeze();
        m_firstLine = 0;
        m_maxLines = limit;
        return;
    }
    if (m_numLines <= limit)
    {
        if (m_firstLine == 0 && m_content.size() == m_numLines)
        {
            m_maxLines = limit;
            if (m_content.capacity() > limit)
            {
                m_content.squeeze();
            }
            return;
        }
        const int content_size = static_cast<int>(m_content.size());
        QVector<entry> new_content;
        new_content.reserve(m_numLines);
        for (int i = 0; i < m_numLines; i++)
        {
            new_content.push_back(
                std::move(m_content[(m_firstLine + i) % content_size]));
        }
        m_content.swap(new_content);
        m_firstLine = 0;
        m_maxLines = limit;
        return;
    }
    // Doesn't fit: discard the oldest log messages.
    const int lead = m_numLines - limit;
    const int content_size = static_cast<int>(m_content.size());
    beginRemoveRows(QModelIndex(), 0, lead - 1);
    QVector<entry> new_content;
    new_content.reserve(limit);
    for (int i = 0; i < limit; i++)
    {
        new_content.push_back(
            std::move(m_content[(m_firstLine + lead + i) % content_size]));
    }
    m_numLines = limit;
    m_content.swap(new_content);
    m_firstLine = 0;
    m_maxLines = limit;
    endRemoveRows();
}

int LogModel::getMaxLines() const
{
    return m_maxLines;
}

void LogModel::setStopOnOverflow(bool stop)
{
    m_stopOnOverflow = stop;
}

void LogModel::setOverflowMessage(const QString& message)
{
    m_overflowMessage = message;
}

void LogModel::setLineWrap(bool state)
{
    if (m_lineWrap != state)
    {
        m_lineWrap = state;
    }
}

bool LogModel::wrapLines() const
{
    return m_lineWrap;
}

MessageLevel::Enum LogModel::previousLevel() const noexcept
{
    if (m_numLines == 0)
    {
        return MessageLevel::Unknown;
    }
    const int content_size = static_cast<int>(m_content.size());
    const int last_row = (m_firstLine + m_numLines - 1) % content_size;
    return m_content[last_row].level;
}

#include "moc_LogModel.cpp"
