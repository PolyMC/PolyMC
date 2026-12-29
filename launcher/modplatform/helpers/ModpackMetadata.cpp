// SPDX-License-Identifier: GPL-3.0-only

#include "ModpackMetadata.h"
#include "Logging.h"

#include <QDebug>
#include <QFileInfo>
#include <QMap>
#include <QObject>
#include <QSet>

#include <utility>
#include <vector>

#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Mod.h"
#include "modplatform/EnsureMetadataTask.h"
#include "tasks/ConcurrentTask.h"

using namespace Qt::StringLiterals;

namespace ModpackMetadata
{

namespace
{
class ModpackMetadataTask : public ConcurrentTask
{
public:
    explicit ModpackMetadataTask(const QDir& index)
        : ConcurrentTask(nullptr, QObject::tr("Generating mod metadata"), 1),
          m_index_dir(index)
    {
    }

    ~ModpackMetadataTask() override
    {
        if (isRunning())
        {
            abort();
        }
    }

    void takeMod(Mod::Ptr mod)
    {
        m_mods.push_back(std::move(mod));
    }

    void disableUpdates(Resource* resource)
    {
        auto metadata = resource->metadata();
        if (!metadata)
        {
            return;
        }

        metadata->do_updates = u"false"_s;
        if (const auto res = Metadata::update(m_index_dir, *metadata); !res)
        {
            qCWarning(lcModPlatform) << res.error();
        }
    }

private:
    QDir m_index_dir;
    std::vector<Mod::Ptr> m_mods;
};
}  // namespace

Task::Ptr createTask(const QDir& mods, const QList<Entry>& entries)
{
    const QDir index_dir(mods.filePath(u".index"_s));

    // One lookup per provider and Modrinth source
    QMap<QString, QList<Entry>> batches;
    for (const auto& entry : entries)
    {
        if (!QFileInfo::exists(mods.filePath(entry.file_name)))
        {
            continue;
        }
        const auto key = u"%1 %2"_s.arg(
            QString::number(static_cast<int>(entry.provider)),
            entry.source.api_url);
        batches[key].append(entry);
    }

    if (batches.isEmpty())
    {
        return nullptr;
    }

    auto sequence = makeUniqueQObjectPtr<ModpackMetadataTask>(index_dir);
    for (const auto& batch : std::as_const(batches))
    {
        QList<Resource*> batch_mods;
        for (const auto& entry : batch)
        {
            auto mod = makeUniqueQObjectPtr<Mod>(
                QFileInfo(mods.filePath(entry.file_name)));
            batch_mods.append(mod.get());
            sequence->takeMod(std::move(mod));
        }

        auto task = makeUniqueQObjectPtr<EnsureMetadataTask>(
            batch_mods, index_dir, batch.first().provider,
            batch.first().source);
        QObject::connect(task.get(), &EnsureMetadataTask::metadataReady,
                         sequence.get(), &ModpackMetadataTask::disableUpdates);
        sequence->addTask(task->takeHashingTask());
        sequence->addTask(std::move(task));
    }

    return sequence;
}

void remove(const QDir& mods, const QStringList& files)
{
    QDir index_dir(mods.filePath(u".index"_s));
    if (files.isEmpty() || !index_dir.exists())
    {
        return;
    }

    const QSet<QString> removed_files(files.cbegin(), files.cend());
    const auto index_files =
        index_dir.entryList({u"*.pw.toml"_s}, QDir::Files | QDir::Hidden);
    for (const auto& index_file : index_files)
    {
        const auto metadata_res = Metadata::get(index_dir, index_file);
        if (metadata_res &&
            removed_files.contains(metadata_res.value().filename))
        {
            qCDebug(lcModPlatform)
                << "Removing the metadata of" << metadata_res.value().filename;
            if (const auto res = Metadata::remove(index_dir, index_file); !res)
            {
                qCWarning(lcModPlatform) << res.error();
            }
        }
    }
}

}  // namespace ModpackMetadata
