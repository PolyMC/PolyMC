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

namespace
{
constexpr QLatin1StringView k_disabled_suffix(".disabled");

bool hasDisabledSuffix(QStringView path) noexcept
{
    if (path.size() <= k_disabled_suffix.size() ||
        !path.endsWith(k_disabled_suffix, Qt::CaseInsensitive))
    {
        return false;
    }
    const QChar prev = path.at(path.size() - k_disabled_suffix.size() - 1);
    return prev != u'/' && prev != u'\\';
}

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

Resource::Resource(QObject* parent) : QObject(parent)
{
}

Resource::Resource(const QFileInfo& file) : QObject()
{
    setFile(file);
}

QString Resource::stripDisabledSuffix(QString path)
{
    if (hasDisabledSuffix(path))
    {
        path.chop(k_disabled_suffix.size());
    }
    return path;
}

QString Resource::withDisabledSuffix(QString path)
{
    if (path.isEmpty() || hasDisabledSuffix(path))
    {
        return path;
    }
    path += k_disabled_suffix;
    return path;
}

QString Resource::toggleDisabledSuffix(QStringView path)
{
    if (path.isEmpty())
    {
        return {};
    }
    if (hasDisabledSuffix(path))
    {
        return path.chopped(k_disabled_suffix.size()).toString();
    }
    QString result;
    result.reserve(path.size() + k_disabled_suffix.size());
    result.append(path);
    result.append(k_disabled_suffix);
    return result;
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
        if (hasDisabledSuffix(file_name))
        {
            file_name.chop(k_disabled_suffix.size());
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

    bool should_enable = !m_enabled;
    if (action == EnableAction::ENABLE)
    {
        should_enable = true;
    }
    else if (action == EnableAction::DISABLE)
    {
        should_enable = false;
    }

    if (m_enabled == should_enable)
    {
        return false;
    }

    const QString old_path = m_file_info.absoluteFilePath();
    const QString new_path = should_enable ? stripDisabledSuffix(old_path)
                                           : withDisabledSuffix(old_path);
    if (new_path == old_path || !QFile::rename(old_path, new_path))
    {
        return false;
    }

    setFile(QFileInfo(new_path));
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

        const auto res = m_metadata ? Metadata::remove(dir, m_metadata->slug)
                                    : Metadata::remove(dir, name());
        if (!res)
        {
            qCWarning(lcMinecraft) << res.error();
        }
    }

    return destroy();
}

#include "moc_Resource.cpp"
