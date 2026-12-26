#include "LogModel.h"

#include <utility>

LogModel::LogModel(QObject* parent) : QAbstractListModel(parent)
{
    m_content.resize(m_maxLines);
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
    const int real_row = (row + m_firstLine) % m_maxLines;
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
    const int line_index = (m_firstLine + m_numLines) % m_maxLines;
    // overflow
    if (m_numLines == m_maxLines)
    {
        if (m_stopOnOverflow)
        {
            // nothing more to do, the buffer is full
            return;
        }
        beginRemoveRows(QModelIndex(), 0, 0);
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
    m_numLines++;
    m_content[line_index].level = level;
    m_content[line_index].line = std::move(line);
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
    m_firstLine = 0;
    m_numLines = 0;
    endResetModel();
}

QString LogModel::toPlainText() const
{
    QString out;
    out.reserve(m_numLines * 80);
    for (int i = 0; i < m_numLines; i++)
    {
        const QString& line = m_content[(m_firstLine + i) % m_maxLines].line;
        out.append(line);
        out.append(QLatin1Char('\n'));
    }
    out.squeeze();
    return out;
}

void LogModel::setMaxLines(int limit)
{
    if (limit <= 0)
    {
        return;
    }
    // no-op
    if (limit == m_maxLines)
    {
        return;
    }
    // if it all still fits in the buffer, and in the new size, just resize it
    if (m_firstLine + m_numLines < m_maxLines &&
        m_firstLine + m_numLines <= limit)
    {
        m_maxLines = limit;
        m_content.resize(limit);
        return;
    }
    // otherwise, we need to reorganize the data because it crosses the wrap
    // boundary
    QVector<entry> new_content;
    new_content.resize(limit);
    if (m_numLines <= limit)
    {
        // if it all fits in the new buffer, just copy it over
        for (int i = 0; i < m_numLines; i++)
        {
            new_content[i] = m_content[(m_firstLine + i) % m_maxLines];
        }
        m_content.swap(new_content);
        m_firstLine = 0;
        m_maxLines = limit;
    }
    else
    {
        // if it doesn't fit, part of the data needs to be thrown away (the
        // oldest log messages)
        const int lead = m_numLines - limit;
        beginRemoveRows(QModelIndex(), 0, lead - 1);
        for (int i = 0; i < limit; i++)
        {
            new_content[i] = m_content[(m_firstLine + lead + i) % m_maxLines];
        }
        m_numLines = limit;
        m_content.swap(new_content);
        m_firstLine = 0;
        m_maxLines = limit;
        endRemoveRows();
    }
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

#include "moc_LogModel.cpp"
