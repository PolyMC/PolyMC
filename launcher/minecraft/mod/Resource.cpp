#include "Resource.h"

#include <QFile>
#include <QRegularExpression>

#include "FileSystem.h"

using namespace Qt::StringLiterals;

Resource::Resource(QObject* parent) : QObject(parent)
{
}

Resource::Resource(const QFileInfo& file) : QObject()
{
    setFile(file);
}

void Resource::setFile(const QFileInfo& file)
{
    m_file_info = file;
    parseFile();
}

void Resource::parseFile()
{
    QString file_name{m_file_info.fileName()};

    m_type = ResourceType::UNKNOWN;
    m_enabled = true;

    m_internal_id = file_name;

    if (m_file_info.isDir())
    {
        m_type = ResourceType::FOLDER;
        m_name = file_name;
    }
    else if (m_file_info.isFile())
    {
        if (file_name.endsWith(u".disabled"_s))
        {
            file_name.chop(9);
            m_enabled = false;
        }

        if (file_name.endsWith(u".zip"_s) || file_name.endsWith(u".jar"_s))
        {
            m_type = ResourceType::ZIPFILE;
            file_name.chop(4);
        }
        else if (file_name.endsWith(u".litemod"_s))
        {
            m_type = ResourceType::LITEMOD;
            file_name.chop(8);
        }
        else
        {
            m_type = ResourceType::SINGLEFILE;
        }

        m_name = file_name;
    }

    m_changed_date_time = m_file_info.lastModified();
}

static void removeThePrefix(QString& string)
{
    static const QRegularExpression regex(
        QStringLiteral("^(?:the|teh) +"),
        QRegularExpression::CaseInsensitiveOption);
    string.remove(regex);
    string = string.trimmed();
}

std::pair<int, bool> Resource::compare(const Resource& other,
                                       SortType type) const
{
    switch (type)
    {
        default:
        case SortType::ENABLED:
            if (enabled() && !other.enabled())
            {
                return {1, type == SortType::ENABLED};
            }
            if (!enabled() && other.enabled())
            {
                return {-1, type == SortType::ENABLED};
            }
            [[fallthrough]];
        case SortType::NAME:
        {
            QString this_name{name()};
            QString other_name{other.name()};

            removeThePrefix(this_name);
            removeThePrefix(other_name);

            const int compare_result =
                QString::compare(this_name, other_name, Qt::CaseInsensitive);
            if (compare_result != 0)
            {
                return {compare_result, type == SortType::NAME};
            }
            [[fallthrough]];
        }
        case SortType::DATE:
            if (dateTimeChanged() > other.dateTimeChanged())
            {
                return {1, type == SortType::DATE};
            }
            if (dateTimeChanged() < other.dateTimeChanged())
            {
                return {-1, type == SortType::DATE};
            }
    }

    return {0, false};
}

bool Resource::applyFilter(QRegularExpression filter) const
{
    return filter.match(name()).hasMatch();
}

bool Resource::enable(EnableAction action)
{
    if (m_type == ResourceType::UNKNOWN || m_type == ResourceType::FOLDER)
    {
        return false;
    }

    QString path = m_file_info.absoluteFilePath();
    QFile file(path);

    bool should_enable = true;
    switch (action)
    {
        case EnableAction::ENABLE:
            should_enable = true;
            break;
        case EnableAction::DISABLE:
            should_enable = false;
            break;
        case EnableAction::TOGGLE:
        default:
            should_enable = !enabled();
            break;
    }

    if (m_enabled == should_enable)
    {
        return false;
    }

    if (should_enable)
    {
        // m_enabled is false, but there's no '.disabled' suffix.
        // TODO: Report error?
        if (!path.endsWith(u".disabled"_s))
        {
            return false;
        }
        path.chop(9);

        if (!file.rename(path))
        {
            return false;
        }
    }
    else
    {
        path += u".disabled"_s;

        if (!file.rename(path))
        {
            return false;
        }
    }

    setFile(QFileInfo(path));

    m_enabled = should_enable;
    return true;
}

bool Resource::destroy()
{
    m_type = ResourceType::UNKNOWN;
    return FS::deletePath(m_file_info.filePath());
}

#include "moc_Resource.cpp"
