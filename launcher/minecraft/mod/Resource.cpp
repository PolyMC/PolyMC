#include "Resource.h"
#include "Logging.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStringView>

#include "FileSystem.h"
#include "modplatform/ModIndex.h"
#include "modplatform/modrinth/ModrinthSource.h"

using namespace Qt::StringLiterals;

Resource::Resource(QObject* parent) : QObject(parent)
{
}

Resource::Resource(const QFileInfo& file) : QObject()
{
    setFile(file);
}

Resource::Resource(const QDir& dir, const Metadata::ModStruct& metadata)
    : Resource(QFileInfo(dir.absoluteFilePath(metadata.filename)))
{
    m_name = metadata.name;
    m_metadata = std::make_shared<Metadata::ModStruct>(metadata);
}

QString Resource::name() const
{
    if (m_metadata && !m_metadata->name.isEmpty())
    {
        return m_metadata->name;
    }
    return m_name;
}

void Resource::setMetadata(std::shared_ptr<Metadata::ModStruct>&& metadata)
{
    if (m_status == ModStatus::NoMetadata)
    {
        m_status = ModStatus::Installed;
    }
    m_metadata = std::move(metadata);
}

QString Resource::provider() const
{
    if (!m_metadata)
    {
        return {};
    }
    if (m_metadata->provider != ModPlatform::Provider::MODRINTH)
    {
        return ModPlatform::ProviderCapabilities::readableName(
            m_metadata->provider);
    }

    auto source = Modrinth::findSource(m_metadata->api_url);
    if (!source)
    {
        // A source that was removed is still named by its host
        source = Modrinth::Source();
        source->api_url = m_metadata->api_url;
    }
    return source->displayName();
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
        if (file_name.endsWith(".disabled"_L1))
        {
            file_name.chop(9);
            m_enabled = false;
        }

        if (file_name.endsWith(".zip"_L1) || file_name.endsWith(".jar"_L1))
        {
            m_type = ResourceType::ZIPFILE;
            file_name.chop(4);
        }
        else if (file_name.endsWith(".litemod"_L1))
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

namespace
{
QStringView stripThePrefix(QStringView text) noexcept
{
    if (text.size() >= 4 &&
        (text.startsWith("the "_L1, Qt::CaseInsensitive) ||
         text.startsWith("teh "_L1, Qt::CaseInsensitive)))
    {
        text = text.sliced(4);
        while (text.startsWith(u' '))
        {
            text = text.sliced(1);
        }
    }
    return text.trimmed();
}
}  // namespace

std::pair<int, bool> Resource::compare(const Resource& other,
                                       SortType type) const
{
    switch (type)
    {
        case SortType::PROVIDER:
        {
            const int compare_result = QString::compare(
                provider(), other.provider(), Qt::CaseInsensitive);
            if (compare_result != 0)
            {
                return {compare_result, true};
            }
            return {compare(other, SortType::NAME).first, false};
        }
        case SortType::DO_UPDATES:
        {
            const bool this_updates = m_metadata &&
                                      m_metadata->hasDoUpdates() &&
                                      m_metadata->do_updates == "true"_L1;
            const bool other_updates = other.m_metadata &&
                                       other.m_metadata->hasDoUpdates() &&
                                       other.m_metadata->do_updates == "true"_L1;
            if (this_updates != other_updates)
            {
                return {this_updates ? 1 : -1, true};
            }
            return {compare(other, SortType::NAME).first, false};
        }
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
            const QString this_name = name();
            const QString other_name = other.name();

            const int compare_result =
                stripThePrefix(this_name).compare(stripThePrefix(other_name),
                                                  Qt::CaseInsensitive);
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
    return filter.matchView(name()).hasMatch() ||
           filter.matchView(m_file_info.fileName()).hasMatch();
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
        if (!path.endsWith(".disabled"_L1))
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
        path += ".disabled"_L1;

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

bool Resource::destroy(QDir& dir, bool preserve)
{
    if (!preserve)
    {
        qCDebug(lcMinecraft)
            << u"Destroying metadata for '%1' on purpose"_s.arg(name());

        if (m_metadata)
        {
            Metadata::remove(dir, m_metadata->slug);
        }
        else
        {
            Metadata::remove(dir, name());
        }
    }

    return destroy();
}

#include "moc_Resource.cpp"
