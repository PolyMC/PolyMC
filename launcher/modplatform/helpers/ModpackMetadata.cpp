// SPDX-License-Identifier: GPL-3.0-only

#include "ModpackMetadata.h"

#include <QDebug>
#include <QEventLoop>
#include <QFileInfo>
#include <QMap>
#include <QObject>
#include <QSet>

#include <utility>

#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Mod.h"
#include "modplatform/EnsureMetadataTask.h"
#include "tasks/ConcurrentTask.h"

namespace ModpackMetadata
{

namespace
{
class ModpackMetadataTask : public ConcurrentTask
{
public:
    explicit ModpackMetadataTask(QDir index_dir)
        : ConcurrentTask(nullptr, "ModpackMetadata", 1),
          m_index_dir(std::move(index_dir))
    {
    }

    ~ModpackMetadataTask() override
    {
        if (isRunning())
        {
            abort();
        }
        qDeleteAll(m_mods);
    }

    void takeMod(Mod* mod)
    {
        m_mods.append(mod);
    }

    void disableUpdates(Mod* mod)
    {
        auto metadata = mod->metadata();
        if (!metadata)
        {
            return;
        }

        metadata->do_updates = "false";
        Metadata::update(m_index_dir, *metadata);
    }

private:
    QDir m_index_dir;
    QList<Mod*> m_mods;
};
}  // namespace

Task::Ptr createTask(const QDir& mods, const QList<Entry>& entries)
{
    QDir index_dir(mods.filePath(".index"));

    // One lookup per provider and Modrinth source
    QMap<QString, QList<Entry>> batches;
    for (const auto& entry : entries)
    {
        if (!QFileInfo::exists(mods.filePath(entry.file_name)))
        {
            continue;
        }
        auto key = QString("%1 %2").arg(
            QString::number(static_cast<int>(entry.provider)),
            entry.source.api_url);
        batches[key].append(entry);
    }

    if (batches.isEmpty())
    {
        return nullptr;
    }

    shared_qobject_ptr<ModpackMetadataTask> sequence(
        new ModpackMetadataTask(index_dir));
    for (const auto& batch : std::as_const(batches))
    {
        QList<Mod*> batch_mods;
        for (const auto& entry : batch)
        {
            auto* mod = new Mod(QFileInfo(mods.filePath(entry.file_name)));
            batch_mods.append(mod);
            sequence->takeMod(mod);
        }

        auto* task = new EnsureMetadataTask(batch_mods, index_dir,
                                            batch.first().provider,
                                            batch.first().source);
        QObject::connect(task, &EnsureMetadataTask::metadataReady,
                         sequence.get(), &ModpackMetadataTask::disableUpdates);
        if (task->getHashingTask())
        {
            sequence->addTask(task->getHashingTask());
        }
        sequence->addTask(task);
    }

    return sequence;
}

void generate(const QDir& mods, const QList<Entry>& entries)
{
    auto sequence = createTask(mods, entries);
    if (!sequence)
    {
        return;
    }

    QEventLoop loop;
    QObject::connect(sequence.get(), &Task::finished, &loop, &QEventLoop::quit);
    sequence->start();
    if (!sequence->isFinished())
    {
        loop.exec();
    }
    if (sequence->isRunning())
    {
        sequence->abort();
    }

    if (!sequence->wasSuccessful())
    {
        qWarning() << "Couldn't look up the mods of the modpack:"
                   << sequence->failReason();
    }
}

void remove(const QDir& mods, const QStringList& files)
{
    QDir index_dir(mods.filePath(".index"));
    if (files.isEmpty() || !index_dir.exists())
    {
        return;
    }

    const QSet<QString> removed_files(files.cbegin(), files.cend());
    const auto index_files =
        index_dir.entryList({"*.pw.toml"}, QDir::Files | QDir::Hidden);
    for (const auto& index_file : index_files)
    {
        auto metadata = Metadata::get(index_dir, index_file);
        if (metadata.isValid() && removed_files.contains(metadata.filename))
        {
            qDebug() << "Removing the metadata of" << metadata.filename;
            Metadata::remove(index_dir, index_file);
        }
    }
}

}  // namespace ModpackMetadata
