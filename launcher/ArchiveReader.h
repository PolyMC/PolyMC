// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QFileInfo>
#include <QString>
#include <cstdint>

#include "Result.h"

struct TransferProgress;
struct archive;
struct archive_entry;

namespace Archive
{

enum class ReadMode
{
    ZipOnly,
    AllSupported,
};

struct EntryInfo
{
    QString m_name;
    QString m_symlink_target;
    QString m_hardlink_target;
    int64_t m_size = 0;
    uint32_t m_mode = 0;
    QDateTime m_modified;
    bool m_is_directory = false;
    bool m_is_regular = false;
    bool m_is_symlink = false;
    bool m_is_hardlink = false;
    bool m_has_mode = false;
};

class Reader
{
public:
    enum class StepStatus
    {
        Entry,
        End,
        Error,
    };

    Reader() noexcept = default;
    ~Reader() noexcept;

    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    Reader(Reader&& other) noexcept;
    Reader& operator=(Reader&& other) noexcept;

    [[nodiscard]] Result<> open(const QString& path,
                                ReadMode mode = ReadMode::ZipOnly);
    void close() noexcept;

    [[nodiscard]] StepStatus nextEntry(EntryInfo& info,
                                       QString* error = nullptr);
    [[nodiscard]] Result<QByteArray> readEntryData();
    [[nodiscard]] Result<int64_t> extractEntryToFile(
        const QString& target, TransferProgress* progress = nullptr);
    [[nodiscard]] bool skipEntry() noexcept;

    [[nodiscard]] int64_t compressedBytesRead() const noexcept;

private:
    struct archive* m_archive = nullptr;
    struct archive_entry* m_entry = nullptr;
};

class ZipWriter
{
public:
    ZipWriter() noexcept = default;
    ~ZipWriter() noexcept;

    ZipWriter(const ZipWriter&) = delete;
    ZipWriter& operator=(const ZipWriter&) = delete;
    ZipWriter(ZipWriter&& other) noexcept;
    ZipWriter& operator=(ZipWriter&& other) noexcept;

    [[nodiscard]] bool open(const QString& path);
    [[nodiscard]] bool close();
    void abortAndFree() noexcept;

    // Whether the entries added from now on are compressed, which they are by
    // default
    void setCompressed(bool compressed) noexcept;

    [[nodiscard]] bool addData(const QString& name, const QByteArray& data);
    [[nodiscard]] bool addDiskFile(const QFileInfo& source,
                                   const QString& relative);
    [[nodiscard]] bool addEntryFromReader(Reader& reader,
                                          const EntryInfo& info);

private:
    struct archive* m_archive = nullptr;
};

}  // namespace Archive
