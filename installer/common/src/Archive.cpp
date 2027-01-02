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

#include "Archive.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <set>

#include <pmc/Endian.h>
#include <pmc/Path.h>
#include <pmc/WinFileSystem.h>
#include <pmc/Zlib.h>

#include "Config.h"
#include "WinUtil.h"

namespace Installer
{

namespace
{

constexpr std::array<uint8_t, 8> k_header_magic = {'P', 'M', 'C', 'P',
                                                   'K', 'G', '0', '1'};
constexpr std::array<uint8_t, 8> k_trailer_magic = {'P', 'M', 'C', 'T',
                                                    'L', 'R', '0', '1'};
constexpr uint32_t k_archive_version = 1;
constexpr size_t k_header_size = 56;
constexpr size_t k_trailer_size = 32;
constexpr size_t k_io_chunk_size = 65536;
constexpr uint64_t k_max_toc_size = 32ull * 1024ull * 1024ull;

struct InputFileSpec
{
    std::wstring m_disk_path;
    std::wstring m_rel_path;
    uint32_t m_flags = k_entry_flag_none;
    uint64_t m_size = 0;
    uint32_t m_crc32 = 0;
};

struct StagedExtractFile
{
    ArchiveEntry m_entry;
    std::wstring m_dest_path;
    std::wstring m_temp_path;
};

struct InflateStreamState
{
    HANDLE m_in = nullptr;
    pmc::InflateGuard m_zguard;
    std::vector<uint8_t> m_in_buf;
    std::vector<uint8_t> m_out_buf;
    uint64_t m_comp_remaining = 0;
    uint32_t m_actual_comp_crc = 0;
    size_t m_out_pos = 0;
    size_t m_out_avail = 0;
    bool m_stream_ended = false;
};

[[nodiscard]] bool inputFileSpecLess(const InputFileSpec& lhs,
                                     const InputFileSpec& rhs) noexcept
{
    return compareIgnoreCase(lhs.m_rel_path, rhs.m_rel_path) < 0;
}

[[nodiscard]] Result<void> collectInputFiles(std::wstring_view root,
                                             std::vector<InputFileSpec>& out)
{
    std::vector<std::wstring> pending_rels;
    pending_rels.emplace_back();

    while (!pending_rels.empty())
    {
        const std::wstring rel = std::move(pending_rels.back());
        pending_rels.pop_back();

        const std::wstring dir =
            rel.empty() ? std::wstring(root) : joinPath(root, rel);
        const std::wstring pattern =
            pmc::fs::toExtendedPath(joinPath(dir, L"*"));

        WIN32_FIND_DATAW fdata{};
        UniqueFind find(FindFirstFileW(pattern.c_str(), &fdata));
        if (!find)
        {
            const DWORD err = GetLastError();
            if (err == ERROR_FILE_NOT_FOUND || err == ERROR_NO_MORE_FILES)
            {
                continue;
            }
            return Unexpected(L"Failed to scan directory '" + dir + L"': " +
                              formatWin32Error(err));
        }

        do
        {
            const std::wstring_view name(fdata.cFileName);
            if (name == L"." || name == L"..")
            {
                continue;
            }
            const std::wstring full_disk = joinPath(dir, name);
            if (pmc::fs::isFindEntrySurrogateReparsePoint(
                    fdata, pmc::fs::toExtendedPath(full_disk)))
            {
                continue;
            }

            const std::wstring child_rel =
                rel.empty() ? std::wstring(name)
                            : rel + L"/" + std::wstring(name);
            if (!pmc::isStrictRelativePath<wchar_t>(child_rel))
            {
                return Unexpected(L"Input contains unsafe relative path: '" +
                                  child_rel + L"'.");
            }

            if ((fdata.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            {
                pending_rels.push_back(child_rel);
            }
            else
            {
                InputFileSpec spec;
                spec.m_disk_path = full_disk;
                spec.m_rel_path = child_rel;
                spec.m_size =
                    (static_cast<uint64_t>(fdata.nFileSizeHigh) << 32u) |
                    static_cast<uint64_t>(fdata.nFileSizeLow);
                out.push_back(std::move(spec));
            }
        } while (FindNextFileW(find.get(), &fdata));

        const DWORD next_err = GetLastError();
        if (next_err != ERROR_NO_MORE_FILES)
        {
            return Unexpected(L"Failed while scanning directory '" + dir +
                              L"': " + formatWin32Error(next_err));
        }
    }

    return {};
}

[[nodiscard]] Result<uint64_t> computeEffectivePayloadEnd(
    HANDLE file, uint64_t filesize)
{
    if (filesize < 64)
    {
        return filesize;
    }

    std::array<uint8_t, 64> dos_hdr{};
    PTRY(seekFile(file, 0));
    PTRY(readExact(file, dos_hdr));
    if (dos_hdr[0] != 'M' || dos_hdr[1] != 'Z')
    {
        return filesize;
    }

    const uint32_t pe_offset = pmc::readLe32(dos_hdr.data() + 60);
    if (static_cast<uint64_t>(pe_offset) + 24 + 128 > filesize)
    {
        return filesize;
    }

    std::array<uint8_t, 24> coff_hdr{};
    PTRY(seekFile(file, pe_offset));
    PTRY(readExact(file, coff_hdr));
    if (coff_hdr[0] != 'P' || coff_hdr[1] != 'E' || coff_hdr[2] != 0 ||
        coff_hdr[3] != 0)
    {
        return filesize;
    }

    const uint16_t opt_size = pmc::readLe16(coff_hdr.data() + 20);
    const uint64_t opt_offset = static_cast<uint64_t>(pe_offset) + 24;
    if (opt_size < 136 || opt_offset + opt_size > filesize)
    {
        return filesize;
    }

    std::array<uint8_t, 160> opt_hdr{};
    const size_t opt_read = opt_size < opt_hdr.size() ? opt_size : opt_hdr.size();
    PTRY(seekFile(file, opt_offset));
    PTRY(readExact(file, std::span<uint8_t>(opt_hdr.data(), opt_read)));

    const uint16_t magic = pmc::readLe16(opt_hdr.data());
    size_t num_rva_rel = 0;
    size_t dir_rel = 0;
    if (magic == 0x10Bu)
    {
        num_rva_rel = 92;
        dir_rel = 96;
    }
    else if (magic == 0x20Bu)
    {
        num_rva_rel = 108;
        dir_rel = 112;
    }
    else
    {
        return filesize;
    }

    const size_t sec_dir_rel =
        dir_rel + static_cast<size_t>(IMAGE_DIRECTORY_ENTRY_SECURITY) * 8u;
    if (sec_dir_rel + 8 > opt_read)
    {
        return filesize;
    }

    const uint32_t num_rvas = pmc::readLe32(opt_hdr.data() + num_rva_rel);
    if (num_rvas <= IMAGE_DIRECTORY_ENTRY_SECURITY)
    {
        return filesize;
    }

    const uint64_t cert_offset = pmc::readLe32(opt_hdr.data() + sec_dir_rel);
    const uint64_t cert_size = pmc::readLe32(opt_hdr.data() + sec_dir_rel + 4);
    if (cert_offset != 0 && cert_size != 0 && cert_offset <= filesize &&
        cert_size <= filesize - cert_offset)
    {
        return cert_offset;
    }
    return filesize;
}

[[nodiscard]] bool parseTrailerAt(HANDLE file, uint64_t endpos,
                                  uint64_t& headeroffset)
{
    if (endpos < k_trailer_size)
    {
        return false;
    }

    std::array<uint8_t, k_trailer_size> buf{};
    if (!seekFile(file, endpos - k_trailer_size) || !readExact(file, buf))
    {
        return false;
    }
    if (std::memcmp(buf.data(), k_trailer_magic.data(),
                    k_trailer_magic.size()) != 0)
    {
        return false;
    }

    const uint32_t version = pmc::readLe32(buf.data() + 24);
    const uint32_t stored_crc = pmc::readLe32(buf.data() + 28);
    const uint32_t actual_crc =
        pmc::crc32Chunked(0, std::span<const uint8_t>(buf.data(), 28));
    if (version != k_archive_version || stored_crc != actual_crc)
    {
        return false;
    }

    const uint64_t hdr_off = pmc::readLe64(buf.data() + 8);
    const uint64_t payload_total = pmc::readLe64(buf.data() + 16);
    if (hdr_off >= endpos || payload_total != endpos - hdr_off)
    {
        return false;
    }

    headeroffset = hdr_off;
    return true;
}

[[nodiscard]] Result<void> locateArchiveTrailer(HANDLE file, uint64_t filesize,
                                                uint64_t& headeroffset,
                                                uint64_t& trailerend)
{
    PTRY_VAR(const uint64_t effective_end,
             computeEffectivePayloadEnd(file, filesize));

    if (parseTrailerAt(file, effective_end, headeroffset))
    {
        trailerend = effective_end;
        return {};
    }
    if (effective_end != filesize)
    {
        for (uint64_t pad = 1; pad <= 7 && pad <= effective_end; ++pad)
        {
            if (parseTrailerAt(file, effective_end - pad, headeroffset))
            {
                trailerend = effective_end - pad;
                return {};
            }
        }
        // Fall back to EOF if the stub itself was signed before packing (its
        // original Security Directory points before the appended payload).
        if (parseTrailerAt(file, filesize, headeroffset))
        {
            trailerend = filesize;
            return {};
        }
    }
    return Unexpected(
        std::wstring(L"Installer payload was not found or is corrupted."));
}

[[nodiscard]] Result<void> parseArchiveToc(std::span<const uint8_t> tocbytes,
                                           uint32_t entrycount,
                                           uint64_t totaluncompressed,
                                           ArchiveMetadata& meta)
{
    meta.m_entries.reserve(entrycount);
    std::set<std::wstring, PathLessIgnoreCase> seen_paths;
    size_t pos = 0;
    uint64_t sum_sizes = 0;

    for (uint32_t i = 0; i < entrycount; ++i)
    {
        if (tocbytes.size() - pos < 20u)
        {
            return Unexpected(
                std::wstring(L"Truncated entry in archive table of contents."));
        }
        const uint32_t path_len = pmc::readLe32(tocbytes.data() + pos);
        const uint32_t flags = pmc::readLe32(tocbytes.data() + pos + 4);
        const uint64_t size = pmc::readLe64(tocbytes.data() + pos + 8);
        const uint32_t file_crc = pmc::readLe32(tocbytes.data() + pos + 16);
        pos += 20;

        if (path_len == 0 || path_len > tocbytes.size() - pos)
        {
            return Unexpected(std::wstring(
                L"Invalid path length in archive table of contents."));
        }
        const std::string_view path_utf8(
            static_cast<const char*>(
                static_cast<const void*>(tocbytes.data() + pos)),
            path_len);
        pos += path_len;

        PTRY_VAR(std::wstring rel_path, utf8ToWide(path_utf8));
        rel_path = toForwardSlashes(rel_path);
        if (!pmc::isStrictRelativePath<wchar_t>(rel_path))
        {
            return Unexpected(L"Archive contains unsafe path: '" + rel_path +
                              L"'.");
        }
        if (!seen_paths.insert(rel_path).second)
        {
            return Unexpected(L"Archive contains duplicate path: '" + rel_path +
                              L"'.");
        }

        if (sum_sizes > UINT64_MAX - size)
        {
            return Unexpected(
                std::wstring(L"Archive uncompressed size overflow."));
        }
        sum_sizes += size;

        ArchiveEntry entry;
        entry.m_rel_path = std::move(rel_path);
        entry.m_flags = flags;
        entry.m_size = size;
        entry.m_crc32 = file_crc;
        meta.m_entries.push_back(std::move(entry));
    }

    if (pos != tocbytes.size() || sum_sizes != totaluncompressed)
    {
        return Unexpected(
            std::wstring(L"Archive table of contents size mismatch."));
    }
    return {};
}

[[nodiscard]] Result<ArchiveMetadata> readMetadataFromHandle(HANDLE file)
{
    PTRY_VAR(const uint64_t file_size, getFileSize(file));
    uint64_t header_offset = 0;
    uint64_t trailer_end = 0;
    PTRY(locateArchiveTrailer(file, file_size, header_offset, trailer_end));

    if (header_offset > trailer_end ||
        k_header_size > trailer_end - header_offset)
    {
        return Unexpected(
            std::wstring(L"Installer archive header is truncated."));
    }

    std::array<uint8_t, k_header_size> hdr{};
    PTRY(seekFile(file, header_offset));
    PTRY(readExact(file, hdr));
    if (std::memcmp(hdr.data(), k_header_magic.data(), k_header_magic.size()) !=
        0)
    {
        return Unexpected(
            std::wstring(L"Installer archive header signature is invalid."));
    }

    const uint32_t version = pmc::readLe32(hdr.data() + 8);
    if (version != k_archive_version)
    {
        return Unexpected(
            std::wstring(L"Unsupported installer archive version."));
    }

    const uint32_t entry_count = pmc::readLe32(hdr.data() + 16);
    const uint32_t toc_crc32 = pmc::readLe32(hdr.data() + 20);
    const uint64_t toc_size = pmc::readLe64(hdr.data() + 24);
    const uint64_t total_uncompressed = pmc::readLe64(hdr.data() + 32);
    const uint64_t compressed_size = pmc::readLe64(hdr.data() + 40);
    const uint32_t compressed_crc32 = pmc::readLe32(hdr.data() + 48);

    if (toc_size > k_max_toc_size)
    {
        return Unexpected(
            std::wstring(L"Installer archive table of contents is too large."));
    }
    if (entry_count == 0 ||
        static_cast<uint64_t>(entry_count) > toc_size / 21u)
    {
        return Unexpected(std::wstring(
            L"Installer archive entry count exceeds table of contents size."));
    }

    const uint64_t toc_offset = header_offset + k_header_size;
    if (toc_size > trailer_end - toc_offset)
    {
        return Unexpected(
            std::wstring(L"Installer archive payload bounds are invalid."));
    }
    const uint64_t data_offset = toc_offset + toc_size;
    if (k_trailer_size > trailer_end - data_offset ||
        compressed_size > trailer_end - data_offset - k_trailer_size)
    {
        return Unexpected(
            std::wstring(L"Installer archive payload bounds are invalid."));
    }

    std::vector<uint8_t> toc_bytes(static_cast<uint32_t>(toc_size));
    if (!toc_bytes.empty())
    {
        PTRY(readExact(file, toc_bytes));
    }
    if (pmc::crc32Chunked(0, toc_bytes) != toc_crc32)
    {
        return Unexpected(std::wstring(
            L"Installer archive table of contents checksum mismatch."));
    }

    ArchiveMetadata meta;
    meta.m_data_offset = data_offset;
    meta.m_compressed_size = compressed_size;
    meta.m_compressed_crc32 = compressed_crc32;
    meta.m_total_uncompressed = total_uncompressed;
    PTRY(parseArchiveToc(toc_bytes, entry_count, total_uncompressed, meta));
    return meta;
}

[[nodiscard]] Result<void> copyFileToHandle(std::wstring_view path, HANDLE out,
                                            uint64_t& bytescopied)
{
    const std::wstring wide(path);
    const std::wstring ext = pmc::fs::toExtendedPath(wide);
    UniqueHandle in(CreateFileW(ext.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                nullptr, OPEN_EXISTING,
                                FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!in)
    {
        return Unexpected(L"Failed to open '" + wide + L"': " +
                          formatWin32Error(GetLastError()));
    }

    std::vector<uint8_t> buf(k_io_chunk_size);
    bytescopied = 0;
    for (;;)
    {
        DWORD read_now = 0;
        if (!ReadFile(in.get(), buf.data(), static_cast<DWORD>(buf.size()),
                      &read_now, nullptr))
        {
            return Unexpected(L"Failed to read '" + wide + L"': " +
                              formatWin32Error(GetLastError()));
        }
        if (read_now == 0)
        {
            break;
        }
        PTRY(writeExact(out, std::span<const uint8_t>(buf.data(), read_now)));
        bytescopied += read_now;
    }
    return {};
}

[[nodiscard]] Result<void> finishFileReplace(std::wstring_view temppath,
                                             std::wstring_view destpath)
{
    const std::wstring ext_temp = pmc::fs::toExtendedPath(temppath);
    const std::wstring ext_dest = pmc::fs::toExtendedPath(destpath);
    DWORD last_err = ERROR_SUCCESS;
    if (!pmc::fs::movePath(ext_temp, ext_dest,
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH,
                           k_io_retry_count, k_io_retry_delay_ms, &last_err))
    {
        DeleteFileW(ext_temp.c_str());
        return Unexpected(L"Failed to replace '" + std::wstring(destpath) +
                          L"': " + formatWin32Error(last_err));
    }
    return {};
}

[[nodiscard]] Result<void> preparePackInputs(
    const PackRequest& req, std::vector<InputFileSpec>& files,
    std::vector<std::string>& utf8paths, uint32_t& tocsize,
    uint64_t& totaluncompressed)
{
    const std::wstring input_dir = normalizePath(req.m_input_dir);
    if (!directoryExists(input_dir))
    {
        return Unexpected(L"Input directory does not exist: '" + input_dir +
                          L"'.");
    }

    PTRY(collectInputFiles(input_dir, files));

    if (!req.m_uninstaller_exe.empty())
    {
        const std::wstring uninst_path = normalizePath(req.m_uninstaller_exe);
        const std::wstring ext_uninst = pmc::fs::toExtendedPath(uninst_path);
        UniqueHandle uninst_file(
            CreateFileW(ext_uninst.c_str(), GENERIC_READ, FILE_SHARE_READ,
                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!uninst_file)
        {
            return Unexpected(L"Failed to open uninstaller binary '" +
                              uninst_path + L"': " +
                              formatWin32Error(GetLastError()));
        }
        PTRY_VAR(const uint64_t uninst_size, getFileSize(uninst_file.get()));

        InputFileSpec spec;
        spec.m_disk_path = uninst_path;
        spec.m_rel_path = std::wstring(InstallerConfig::k_uninstaller_name);
        spec.m_flags = k_entry_flag_uninstaller;
        spec.m_size = uninst_size;
        files.push_back(std::move(spec));
    }

    if (files.empty())
    {
        return Unexpected(std::wstring(L"Input directory contains no files."));
    }
    if (files.size() > static_cast<size_t>(UINT32_MAX))
    {
        return Unexpected(
            std::wstring(L"Input directory contains too many files."));
    }

    std::sort(files.begin(), files.end(), inputFileSpecLess);
    for (size_t i = 1; i < files.size(); ++i)
    {
        if (equalsIgnoreCase(files[i - 1].m_rel_path, files[i].m_rel_path))
        {
            return Unexpected(L"Duplicate file path in archive input: '" +
                              files[i].m_rel_path + L"'.");
        }
    }

    utf8paths.reserve(files.size());
    uint64_t toc_acc = 0;
    totaluncompressed = 0;
    for (const InputFileSpec& spec : files)
    {
        PTRY_VAR(std::string path_utf8, wideToUtf8(spec.m_rel_path));
        if (path_utf8.size() > static_cast<size_t>(UINT32_MAX))
        {
            return Unexpected(L"Archive path is too long: '" + spec.m_rel_path +
                              L"'.");
        }
        const uint64_t entry_toc = 20ull + path_utf8.size();
        if (toc_acc > k_max_toc_size - entry_toc)
        {
            return Unexpected(std::wstring(
                L"Archive table of contents exceeds maximum size limit."));
        }
        toc_acc += entry_toc;
        if (totaluncompressed > UINT64_MAX - spec.m_size)
        {
            return Unexpected(
                std::wstring(L"Total uncompressed archive size overflow."));
        }
        totaluncompressed += spec.m_size;
        utf8paths.push_back(std::move(path_utf8));
    }

    tocsize = static_cast<uint32_t>(toc_acc);
    return {};
}

[[nodiscard]] Result<void> drainDeflateStream(z_stream& stream, int flush,
                                              HANDLE out,
                                              std::span<uint8_t> outbuf,
                                              uint32_t& compcrc,
                                              uint64_t& compbytes)
{
    for (;;)
    {
        if (flush == Z_NO_FLUSH && stream.avail_in == 0)
        {
            break;
        }
        stream.next_out = outbuf.data();
        stream.avail_out = static_cast<uInt>(outbuf.size());
        const int zres = deflate(&stream, flush);
        const bool ok = flush == Z_FINISH
                            ? (zres == Z_OK || zres == Z_STREAM_END)
                            : (zres == Z_OK);
        if (!ok)
        {
            return Unexpected(
                std::wstring(flush == Z_FINISH
                                 ? L"Failed to finalize zlib stream."
                                 : L"zlib compression failed."));
        }
        const size_t produced = outbuf.size() - stream.avail_out;
        if (produced > 0)
        {
            const std::span<const uint8_t> chunk(outbuf.data(), produced);
            compcrc = pmc::crc32Chunked(compcrc, chunk);
            PTRY(writeExact(out, chunk));
            compbytes += produced;
        }
        if (flush == Z_FINISH && zres == Z_STREAM_END)
        {
            break;
        }
    }
    return {};
}

[[nodiscard]] Result<PackStats> writePackedArchive(
    HANDLE out, std::wstring_view stubexe, std::vector<InputFileSpec>& files,
    const std::vector<std::string>& utf8paths, uint32_t tocsize,
    uint64_t totaluncompressed)
{
    uint64_t stub_bytes = 0;
    if (!stubexe.empty())
    {
        PTRY(copyFileToHandle(stubexe, out, stub_bytes));
    }

    const uint32_t stub_pad =
        static_cast<uint32_t>((8u - (stub_bytes % 8u)) % 8u);
    if (stub_pad > 0)
    {
        std::array<uint8_t, 8> zeros{};
        PTRY(writeExact(out, std::span<const uint8_t>(zeros.data(), stub_pad)));
        stub_bytes += stub_pad;
    }

    const uint64_t header_offset = stub_bytes;
    std::vector<uint8_t> placeholder(k_header_size + tocsize, 0);
    PTRY(writeExact(out, placeholder));

    pmc::DeflateGuard zguard;
    if (zguard.init(Z_BEST_COMPRESSION) != Z_OK)
    {
        return Unexpected(
            std::wstring(L"Failed to initialize zlib compressor."));
    }

    std::vector<uint8_t> in_buf(k_io_chunk_size);
    std::vector<uint8_t> out_buf(k_io_chunk_size);
    uint64_t compressed_bytes = 0;
    uint32_t compressed_crc = 0;

    for (InputFileSpec& spec : files)
    {
        const std::wstring ext_in = pmc::fs::toExtendedPath(spec.m_disk_path);
        UniqueHandle in(CreateFileW(
            ext_in.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (!in)
        {
            return Unexpected(L"Failed to open input file '" +
                              spec.m_disk_path + L"': " +
                              formatWin32Error(GetLastError()));
        }

        PTRY_VAR(const uint64_t cur_size, getFileSize(in.get()));
        if (cur_size != spec.m_size)
        {
            return Unexpected(L"Input file changed size during packing: '" +
                              spec.m_disk_path + L"'.");
        }

        uint64_t remaining = spec.m_size;
        uint32_t file_crc = 0;
        while (remaining > 0)
        {
            const DWORD to_read = remaining < in_buf.size()
                                      ? static_cast<DWORD>(remaining)
                                      : static_cast<DWORD>(in_buf.size());
            DWORD got = 0;
            if (!ReadFile(in.get(), in_buf.data(), to_read, &got, nullptr))
            {
                return Unexpected(L"Failed to read input file '" +
                                  spec.m_disk_path + L"': " +
                                  formatWin32Error(GetLastError()));
            }
            if (got == 0)
            {
                return Unexpected(
                    L"Unexpected end of file (file shrank during packing): '" +
                    spec.m_disk_path + L"'.");
            }

            file_crc = pmc::crc32Chunked(
                file_crc, std::span<const uint8_t>(in_buf.data(), got));
            remaining -= got;

            zguard.m_stream.next_in = in_buf.data();
            zguard.m_stream.avail_in = static_cast<uInt>(got);
            PTRY(drainDeflateStream(zguard.m_stream, Z_NO_FLUSH, out, out_buf,
                                    compressed_crc, compressed_bytes));
        }

        uint8_t extra_byte = 0;
        DWORD extra_got = 0;
        if (ReadFile(in.get(), &extra_byte, 1, &extra_got, nullptr) &&
            extra_got > 0)
        {
            return Unexpected(L"Input file grew during packing: '" +
                              spec.m_disk_path + L"'.");
        }
        spec.m_crc32 = file_crc;
    }

    zguard.m_stream.next_in = nullptr;
    zguard.m_stream.avail_in = 0;
    PTRY(drainDeflateStream(zguard.m_stream, Z_FINISH, out, out_buf,
                            compressed_crc, compressed_bytes));

    // Pad before trailer so final file size is 8-byte aligned (clean for
    // Authenticode signing).
    const uint64_t pos_before_pad =
        header_offset + k_header_size + tocsize + compressed_bytes;
    const uint32_t end_pad = static_cast<uint32_t>(
        (8u - ((pos_before_pad + k_trailer_size) % 8u)) % 8u);
    if (end_pad > 0)
    {
        std::array<uint8_t, 8> zeros{};
        PTRY(writeExact(out, std::span<const uint8_t>(zeros.data(), end_pad)));
    }

    const uint64_t total_output = pos_before_pad + end_pad + k_trailer_size;

    std::array<uint8_t, k_trailer_size> trailer{};
    std::memcpy(trailer.data(), k_trailer_magic.data(), k_trailer_magic.size());
    pmc::writeLe64(trailer.data() + 8, header_offset);
    pmc::writeLe64(trailer.data() + 16, total_output - header_offset);
    pmc::writeLe32(trailer.data() + 24, k_archive_version);
    const uint32_t trailer_crc =
        pmc::crc32Chunked(0, std::span<const uint8_t>(trailer.data(), 28));
    pmc::writeLe32(trailer.data() + 28, trailer_crc);
    PTRY(writeExact(out, trailer));

    std::vector<uint8_t> toc_bytes;
    toc_bytes.reserve(tocsize);
    for (size_t i = 0; i < files.size(); ++i)
    {
        const InputFileSpec& spec = files[i];
        const std::string& path_utf8 = utf8paths[i];
        std::array<uint8_t, 20> entry_hdr{};
        pmc::writeLe32(entry_hdr.data(),
                       static_cast<uint32_t>(path_utf8.size()));
        pmc::writeLe32(entry_hdr.data() + 4, spec.m_flags);
        pmc::writeLe64(entry_hdr.data() + 8, spec.m_size);
        pmc::writeLe32(entry_hdr.data() + 16, spec.m_crc32);
        toc_bytes.insert(toc_bytes.end(), entry_hdr.begin(), entry_hdr.end());
        const auto* path_bytes = static_cast<const uint8_t*>(
            static_cast<const void*>(path_utf8.data()));
        toc_bytes.insert(toc_bytes.end(), path_bytes,
                         path_bytes + path_utf8.size());
    }
    const uint32_t toc_crc = pmc::crc32Chunked(0, toc_bytes);

    std::array<uint8_t, k_header_size> hdr{};
    std::memcpy(hdr.data(), k_header_magic.data(), k_header_magic.size());
    pmc::writeLe32(hdr.data() + 8, k_archive_version);
    pmc::writeLe32(hdr.data() + 12, 0);
    pmc::writeLe32(hdr.data() + 16, static_cast<uint32_t>(files.size()));
    pmc::writeLe32(hdr.data() + 20, toc_crc);
    pmc::writeLe64(hdr.data() + 24, tocsize);
    pmc::writeLe64(hdr.data() + 32, totaluncompressed);
    pmc::writeLe64(hdr.data() + 40, compressed_bytes);
    pmc::writeLe32(hdr.data() + 48, compressed_crc);
    pmc::writeLe32(hdr.data() + 52, 0);

    PTRY(seekFile(out, header_offset));
    PTRY(writeExact(out, hdr));
    PTRY(writeExact(out, toc_bytes));
    if (!FlushFileBuffers(out))
    {
        return Unexpected(L"Failed to flush output archive: " +
                          formatWin32Error(GetLastError()));
    }

    PackStats stats;
    stats.m_file_count = static_cast<uint32_t>(files.size());
    stats.m_uncompressed_bytes = totaluncompressed;
    stats.m_compressed_bytes = compressed_bytes;
    stats.m_output_bytes = total_output;
    return stats;
}

void cleanupStagedFiles(const std::vector<StagedExtractFile>& staged,
                        size_t startidx, std::wstring_view destdir)
{
    for (size_t i = staged.size(); i > startidx; --i)
    {
        const StagedExtractFile& sf = staged[i - 1];
        if (!sf.m_temp_path.empty())
        {
            (void)deleteFileWithRetry(sf.m_temp_path);
            removeEmptyDirectoriesUpTo(pmc::fs::parentDirectory(sf.m_temp_path),
                                       destdir);
        }
    }
}

void rollbackCommittedFiles(const std::vector<ExtractBackupEntry>& committed,
                            std::wstring_view destdir)
{
    for (auto it = committed.rbegin(); it != committed.rend(); ++it)
    {
        if (hasReparsePointInChain(it->m_dest_path, destdir))
        {
            continue;
        }
        if (it->m_had_existing && !it->m_backup_path.empty())
        {
            if (hasReparsePointInChain(it->m_backup_path, destdir))
            {
                continue;
            }
            const std::wstring ext_bak =
                pmc::fs::toExtendedPath(it->m_backup_path);
            const std::wstring ext_dest =
                pmc::fs::toExtendedPath(it->m_dest_path);
            // Leave backup intact if restore fails transiently so the user's
            // original file is never destroyed.
            (void)pmc::fs::movePath(
                ext_bak, ext_dest,
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH,
                k_io_retry_count, k_io_retry_delay_ms);
        }
        else if (isPathInside(it->m_dest_path, destdir))
        {
            (void)deleteFileWithRetry(it->m_dest_path);
            removeEmptyDirectoriesUpTo(pmc::fs::parentDirectory(it->m_dest_path),
                                       destdir);
        }
    }
}

[[nodiscard]] Result<void> feedCompressedChunk(InflateStreamState& state,
                                               const wchar_t* errmsg)
{
    if (state.m_zguard.m_stream.avail_in != 0 || state.m_comp_remaining == 0)
    {
        return {};
    }

    const DWORD to_read =
        state.m_comp_remaining < state.m_in_buf.size()
            ? static_cast<DWORD>(state.m_comp_remaining)
            : static_cast<DWORD>(state.m_in_buf.size());
    DWORD got = 0;
    if (!ReadFile(state.m_in, state.m_in_buf.data(), to_read, &got, nullptr) ||
        got == 0)
    {
        return Unexpected(std::wstring(errmsg));
    }

    state.m_actual_comp_crc = pmc::crc32Chunked(
        state.m_actual_comp_crc,
        std::span<const uint8_t>(state.m_in_buf.data(), got));
    state.m_comp_remaining -= got;
    state.m_zguard.m_stream.next_in = state.m_in_buf.data();
    state.m_zguard.m_stream.avail_in = static_cast<uInt>(got);
    return {};
}

[[nodiscard]] Result<void> pumpInflateEntry(InflateStreamState& state,
                                            const ArchiveEntry& entry,
                                            HANDLE outfile, bool skipfile,
                                            uint64_t& bytesdone)
{
    uint64_t remaining = entry.m_size;
    uint32_t file_crc = 0;

    while (remaining > 0)
    {
        if (state.m_out_pos == state.m_out_avail)
        {
            if (state.m_stream_ended)
            {
                return Unexpected(
                    std::wstring(L"Compressed archive ended prematurely."));
            }
            PTRY(feedCompressedChunk(state,
                                     L"Failed to read compressed archive."));

            state.m_zguard.m_stream.next_out = state.m_out_buf.data();
            state.m_zguard.m_stream.avail_out =
                static_cast<uInt>(state.m_out_buf.size());
            const int zres = inflate(&state.m_zguard.m_stream, Z_NO_FLUSH);
            if (zres != Z_OK && zres != Z_STREAM_END)
            {
                return Unexpected(std::wstring(
                    L"Installer archive decompression failed (corrupt "
                    L"download)."));
            }
            state.m_out_pos = 0;
            state.m_out_avail =
                state.m_out_buf.size() - state.m_zguard.m_stream.avail_out;
            if (zres == Z_STREAM_END)
            {
                state.m_stream_ended = true;
            }
            if (state.m_out_avail == 0 && state.m_stream_ended)
            {
                return Unexpected(
                    std::wstring(L"Compressed archive ended prematurely."));
            }
            continue;
        }

        const size_t avail_here = state.m_out_avail - state.m_out_pos;
        const uint32_t take = remaining < avail_here
                                  ? static_cast<uint32_t>(remaining)
                                  : static_cast<uint32_t>(avail_here);
        const std::span<const uint8_t> slice(
            state.m_out_buf.data() + state.m_out_pos, take);
        file_crc = pmc::crc32Chunked(file_crc, slice);
        if (!skipfile)
        {
            PTRY(writeExact(outfile, slice));
        }
        state.m_out_pos += take;
        remaining -= take;
        bytesdone += take;
    }

    if (file_crc != entry.m_crc32)
    {
        return Unexpected(L"Checksum mismatch while extracting '" +
                          entry.m_rel_path + L"'.");
    }
    return {};
}

[[nodiscard]] Result<void> stageArchiveEntries(
    HANDLE in, const ArchiveMetadata& meta, const ExtractRequest& req,
    std::wstring_view destdir, std::wstring_view canondest,
    std::vector<StagedExtractFile>& staged)
{
    InflateStreamState state;
    state.m_in = in;
    state.m_in_buf.resize(k_io_chunk_size);
    state.m_out_buf.resize(k_io_chunk_size);
    state.m_comp_remaining = meta.m_compressed_size;
    if (state.m_zguard.init() != Z_OK)
    {
        return Unexpected(
            std::wstring(L"Failed to initialize zlib decompressor."));
    }

    staged.reserve(meta.m_entries.size());
    uint64_t bytes_done = 0;
    const uint32_t file_count = static_cast<uint32_t>(meta.m_entries.size());

    for (uint32_t idx = 0; idx < file_count; ++idx)
    {
        const ArchiveEntry& entry = meta.m_entries[idx];
        const bool skip_file =
            req.m_skip_uninstaller &&
            (entry.m_flags & k_entry_flag_uninstaller) != 0;

        if (req.m_on_progress != nullptr)
        {
            ExtractProgress prog;
            prog.m_current_file = entry.m_rel_path;
            prog.m_file_index = idx;
            prog.m_file_count = file_count;
            prog.m_bytes_done = bytes_done;
            prog.m_bytes_total = meta.m_total_uncompressed;
            if (!req.m_on_progress(req.m_progress_ctx, prog))
            {
                return Unexpected(std::wstring(L"Installation was cancelled."));
            }
        }

        std::wstring dest_path;
        std::wstring parent;
        std::wstring temp_path;
        UniqueHandle out_file;
        std::wstring entry_err;

        do
        {
            if (!skip_file)
            {
                if (!pmc::isStrictRelativePath<wchar_t>(entry.m_rel_path))
                {
                    entry_err = L"Unsafe archive path: '" + entry.m_rel_path +
                                L"'.";
                    break;
                }
                dest_path = joinPath(destdir, entry.m_rel_path);
                if (!isPathInside(dest_path, destdir))
                {
                    entry_err = L"Archive entry escapes target folder: '" +
                                entry.m_rel_path + L"'.";
                    break;
                }
                parent = pmc::fs::parentDirectory(dest_path);
                auto dir_res = ensureDirectorySafe(parent, destdir);
                if (!dir_res)
                {
                    entry_err = dir_res.error();
                    break;
                }
                if (pmc::fs::isReparsePointPath(dest_path))
                {
                    entry_err = L"Refusing to extract through reparse point: '" +
                                dest_path + L"'.";
                    break;
                }
                auto tmp_res = createUniqueTempFile(
                    parent, fileNamePart(dest_path), temp_path, canondest);
                if (!tmp_res)
                {
                    entry_err = tmp_res.error();
                    break;
                }
                out_file = std::move(tmp_res).value();
            }

            auto pump_res = pumpInflateEntry(state, entry, out_file.get(),
                                             skip_file, bytes_done);
            if (!pump_res)
            {
                entry_err = pump_res.error();
                break;
            }
        } while (false);

        if (!entry_err.empty())
        {
            out_file.reset();
            if (!temp_path.empty())
            {
                DeleteFileW(pmc::fs::toExtendedPath(temp_path).c_str());
            }
            if (!parent.empty())
            {
                removeEmptyDirectoriesUpTo(parent, destdir);
            }
            return Unexpected(std::move(entry_err));
        }

        if (!skip_file)
        {
            out_file.reset();
            StagedExtractFile sf;
            sf.m_entry = entry;
            sf.m_dest_path = std::move(dest_path);
            sf.m_temp_path = std::move(temp_path);
            staged.push_back(std::move(sf));
        }
    }

    if (state.m_out_pos != state.m_out_avail)
    {
        return Unexpected(std::wstring(
            L"Archive contains unexpected trailing uncompressed data."));
    }

    // Drain any remaining compressed bytes / Z_STREAM_END marker.
    while (!state.m_stream_ended)
    {
        PTRY(feedCompressedChunk(state,
                                 L"Failed to read trailing archive bytes."));
        state.m_zguard.m_stream.next_out = state.m_out_buf.data();
        state.m_zguard.m_stream.avail_out =
            static_cast<uInt>(state.m_out_buf.size());
        const int zres = inflate(&state.m_zguard.m_stream, Z_NO_FLUSH);
        if (state.m_zguard.m_stream.avail_out != state.m_out_buf.size())
        {
            return Unexpected(std::wstring(
                L"Archive contains unexpected trailing uncompressed data."));
        }
        if (zres == Z_STREAM_END)
        {
            state.m_stream_ended = true;
            break;
        }
        if (zres != Z_OK ||
            (state.m_comp_remaining == 0 &&
             state.m_zguard.m_stream.avail_in == 0))
        {
            return Unexpected(std::wstring(
                L"Archive contains unexpected trailing compressed data."));
        }
    }

    if (state.m_comp_remaining != 0 || state.m_zguard.m_stream.avail_in != 0 ||
        state.m_actual_comp_crc != meta.m_compressed_crc32)
    {
        return Unexpected(
            std::wstring(L"Compressed archive checksum verification failed."));
    }
    return {};
}

[[nodiscard]] Result<ExtractResult> commitStagedFiles(
    const std::vector<StagedExtractFile>& staged, std::wstring_view destdir,
    bool defer_backup_cleanup)
{
    ExtractResult result;
    result.m_written_entries.reserve(staged.size());
    std::vector<ExtractBackupEntry> committed;
    committed.reserve(staged.size());

    std::wstring commit_err;
    size_t failed_idx = staged.size();

    if (hasReparsePointInChain(destdir))
    {
        cleanupStagedFiles(staged, 0, destdir);
        return Unexpected(L"Refusing to commit through reparse point: '" +
                          std::wstring(destdir) + L"'.");
    }

    for (size_t i = 0; i < staged.size(); ++i)
    {
        const StagedExtractFile& sf = staged[i];
        if (hasReparsePointInChain(sf.m_dest_path, destdir) ||
            hasReparsePointInChain(sf.m_temp_path, destdir))
        {
            failed_idx = i;
            commit_err =
                L"Refusing to overwrite reparse point: '" + sf.m_dest_path +
                L"'.";
            break;
        }

        ExtractBackupEntry cf;
        cf.m_dest_path = sf.m_dest_path;
        if (fileExists(sf.m_dest_path))
        {
            const std::wstring parent =
                pmc::fs::parentDirectory(sf.m_dest_path);
            const std::wstring_view stem = fileNamePart(sf.m_dest_path);
            const std::wstring_view short_stem =
                stem.size() > 64 ? stem.substr(0, 64) : stem;
            cf.m_backup_path = joinPath(parent, std::wstring(short_stem) +
                                                    L"." + generateUniqueId() +
                                                    L".bak");
            const std::wstring ext_dest =
                pmc::fs::toExtendedPath(sf.m_dest_path);
            const std::wstring ext_bak =
                pmc::fs::toExtendedPath(cf.m_backup_path);
            DWORD bak_err = ERROR_SUCCESS;
            if (!pmc::fs::movePath(ext_dest, ext_bak, MOVEFILE_REPLACE_EXISTING,
                                   k_io_retry_count, k_io_retry_delay_ms,
                                   &bak_err))
            {
                failed_idx = i;
                commit_err = L"Failed to back up '" + sf.m_dest_path + L"': " +
                             formatWin32Error(bak_err);
                break;
            }
            cf.m_had_existing = true;
        }

        const bool had_existing = cf.m_had_existing;
        if (had_existing)
        {
            committed.push_back(std::move(cf));
        }

        auto rep_res = finishFileReplace(sf.m_temp_path, sf.m_dest_path);
        if (!rep_res)
        {
            failed_idx = i;
            commit_err = rep_res.error();
            break;
        }

        if (!had_existing)
        {
            committed.push_back(std::move(cf));
        }
        result.m_written_entries.push_back(sf.m_entry);
        result.m_bytes_written += sf.m_entry.m_size;
    }

    if (!commit_err.empty())
    {
        cleanupStagedFiles(staged, failed_idx, destdir);
        rollbackCommittedFiles(committed, destdir);
        return Unexpected(std::move(commit_err));
    }

    if (defer_backup_cleanup)
    {
        result.m_committed_files = std::move(committed);
    }
    else
    {
        cleanupExtractBackups(committed);
    }
    return result;
}

}  // namespace

Result<ArchiveMetadata> readArchiveMetadata(std::wstring_view path)
{
    const std::wstring wide(path);
    const std::wstring ext = pmc::fs::toExtendedPath(wide);
    UniqueHandle file(CreateFileW(ext.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                                  nullptr));
    if (!file)
    {
        return Unexpected(L"Failed to open installer executable '" + wide +
                          L"': " + formatWin32Error(GetLastError()));
    }
    return readMetadataFromHandle(file.get());
}

Result<PackStats> packArchive(const PackRequest& req)
{
    std::vector<InputFileSpec> files;
    std::vector<std::string> utf8_paths;
    uint32_t toc_size = 0;
    uint64_t total_uncompressed = 0;
    PTRY(preparePackInputs(req, files, utf8_paths, toc_size,
                           total_uncompressed));

    const std::wstring output_path = normalizePath(req.m_output_exe);
    const std::wstring output_parent = pmc::fs::parentDirectory(output_path);
    if (!output_parent.empty())
    {
        PTRY(ensureDirectoryRecursive(output_parent));
    }
    const std::wstring canon_out_parent =
        output_parent.empty()
            ? std::wstring{}
            : normalizePath(
                  pmc::fs::resolveCanonicalExistingPrefix(output_parent));

    std::wstring temp_output;
    PTRY_VAR(UniqueHandle out,
             createUniqueTempFile(output_parent, fileNamePart(output_path),
                                  temp_output, canon_out_parent));
    auto write_res =
        writePackedArchive(out.get(), req.m_stub_exe, files, utf8_paths,
                           toc_size, total_uncompressed);
    out.reset();
    if (!write_res)
    {
        DeleteFileW(pmc::fs::toExtendedPath(temp_output).c_str());
        return write_res.takeError();
    }

    PTRY(finishFileReplace(temp_output, output_path));
    return write_res;
}

Result<ExtractResult> extractArchive(const ExtractRequest& req)
{
    const std::wstring archive_path = normalizePath(req.m_archive_path);
    const std::wstring ext_archive = pmc::fs::toExtendedPath(archive_path);
    const std::wstring dest_dir = normalizePath(req.m_dest_dir);

    UniqueHandle in(CreateFileW(ext_archive.c_str(), GENERIC_READ,
                                FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!in)
    {
        return Unexpected(L"Failed to open archive '" + archive_path + L"': " +
                          formatWin32Error(GetLastError()));
    }

    PTRY_VAR(const ArchiveMetadata meta, readMetadataFromHandle(in.get()));
    if (hasReparsePointInChain(dest_dir))
    {
        return Unexpected(L"Refusing to extract through reparse point: '" +
                          dest_dir + L"'.");
    }
    PTRY(ensureDirectoryRecursive(dest_dir));
    if (hasReparsePointInChain(dest_dir))
    {
        return Unexpected(L"Refusing to extract through reparse point: '" +
                          dest_dir + L"'.");
    }
    const std::wstring canon_dest =
        normalizePath(pmc::fs::resolveCanonicalExistingPrefix(dest_dir));
    PTRY(seekFile(in.get(), meta.m_data_offset));

    // Phase 1: extract and verify all entries into unique staged files before
    // replacing any existing destination file (transactional commit).
    std::vector<StagedExtractFile> staged;
    auto stage_res =
        stageArchiveEntries(in.get(), meta, req, dest_dir, canon_dest, staged);
    if (!stage_res)
    {
        cleanupStagedFiles(staged, 0, dest_dir);
        return stage_res.takeError();
    }

    // Phase 2: commit all verified staged files atomically (non-cancellable).
    // Any pre-existing destination file is moved aside to a unique backup so
    // a mid-commit I/O error cleanly restores the previous installation.
    if (req.m_on_progress != nullptr)
    {
        const uint32_t file_count = static_cast<uint32_t>(meta.m_entries.size());
        ExtractProgress fin_prog;
        fin_prog.m_file_index = file_count;
        fin_prog.m_file_count = file_count;
        fin_prog.m_bytes_done = meta.m_total_uncompressed;
        fin_prog.m_bytes_total = meta.m_total_uncompressed;
        (void)req.m_on_progress(req.m_progress_ctx, fin_prog);
    }

    return commitStagedFiles(staged, dest_dir, req.m_defer_backup_cleanup);
}

void cleanupExtractBackups(const std::vector<ExtractBackupEntry>& committed)
{
    for (const ExtractBackupEntry& cf : committed)
    {
        if (cf.m_had_existing && !cf.m_backup_path.empty())
        {
            (void)deleteFileWithRetry(cf.m_backup_path);
        }
    }
}

void rollbackExtractFiles(const std::vector<ExtractBackupEntry>& committed,
                          std::wstring_view destdir)
{
    rollbackCommittedFiles(committed, destdir);
}

}  // namespace Installer
