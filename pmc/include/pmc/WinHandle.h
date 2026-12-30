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

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <pmc/BitCast.h>

namespace pmc
{

inline constexpr DWORD k_load_library_search_system32 = 0x00000800u;

template <typename Fn>
[[nodiscard]] inline Fn loadProc(HMODULE mod, LPCSTR name) noexcept
{
    return mod != nullptr ? bitCast<Fn>(GetProcAddress(mod, name)) : nullptr;
}

// Loads a Windows system DLL strictly from System32, with fallback for
// unpatched Windows 7 SP1 systems lacking KB2533623. When cached is true,
// returns an existing module handle if already loaded (caller must not free).
[[nodiscard]] HMODULE loadSystemLibrary(const wchar_t* name,
                                        bool cached = false) noexcept;

class UniqueHandle
{
public:
    UniqueHandle() noexcept = default;

    explicit UniqueHandle(HANDLE handle) noexcept : m_handle(handle)
    {
    }

    ~UniqueHandle() noexcept
    {
        reset();
    }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept : m_handle(other.release())
    {
    }

    UniqueHandle& operator=(UniqueHandle&& other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }

    void reset(HANDLE handle = nullptr) noexcept
    {
        if (m_handle == handle)
        {
            return;
        }
        if (valid())
        {
            CloseHandle(m_handle);
        }
        m_handle = handle;
    }

    [[nodiscard]] HANDLE release() noexcept
    {
        HANDLE handle = m_handle;
        m_handle = nullptr;
        return handle;
    }

    [[nodiscard]] HANDLE get() const noexcept
    {
        return m_handle;
    }

    [[nodiscard]] HANDLE* put() noexcept
    {
        reset();
        return &m_handle;
    }

    [[nodiscard]] bool valid() const noexcept
    {
        return m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE;
    }

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return valid();
    }

private:
    HANDLE m_handle = nullptr;
};

class UniqueFind
{
public:
    UniqueFind() noexcept = default;

    explicit UniqueFind(HANDLE handle) noexcept : m_handle(handle)
    {
    }

    ~UniqueFind() noexcept
    {
        reset();
    }

    UniqueFind(const UniqueFind&) = delete;
    UniqueFind& operator=(const UniqueFind&) = delete;

    UniqueFind(UniqueFind&& other) noexcept : m_handle(other.release())
    {
    }

    UniqueFind& operator=(UniqueFind&& other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }

    void reset(HANDLE handle = INVALID_HANDLE_VALUE) noexcept
    {
        if (m_handle == handle)
        {
            return;
        }
        if (valid())
        {
            FindClose(m_handle);
        }
        m_handle = handle;
    }

    [[nodiscard]] HANDLE release() noexcept
    {
        HANDLE handle = m_handle;
        m_handle = INVALID_HANDLE_VALUE;
        return handle;
    }

    [[nodiscard]] HANDLE get() const noexcept
    {
        return m_handle;
    }

    [[nodiscard]] bool valid() const noexcept
    {
        return m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE;
    }

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return valid();
    }

private:
    HANDLE m_handle = INVALID_HANDLE_VALUE;
};

class UniqueHKey
{
public:
    UniqueHKey() noexcept = default;

    explicit UniqueHKey(HKEY key) noexcept : m_key(key)
    {
    }

    ~UniqueHKey() noexcept
    {
        reset();
    }

    UniqueHKey(const UniqueHKey&) = delete;
    UniqueHKey& operator=(const UniqueHKey&) = delete;

    UniqueHKey(UniqueHKey&& other) noexcept : m_key(other.release())
    {
    }

    UniqueHKey& operator=(UniqueHKey&& other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }

    void reset(HKEY key = nullptr) noexcept
    {
        if (m_key == key)
        {
            return;
        }
        if (m_key != nullptr)
        {
            RegCloseKey(m_key);
        }
        m_key = key;
    }

    [[nodiscard]] HKEY release() noexcept
    {
        HKEY key = m_key;
        m_key = nullptr;
        return key;
    }

    [[nodiscard]] HKEY get() const noexcept
    {
        return m_key;
    }

    [[nodiscard]] HKEY* put() noexcept
    {
        reset();
        return &m_key;
    }

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return m_key != nullptr;
    }

private:
    HKEY m_key = nullptr;
};

class UniqueModule
{
public:
    UniqueModule() noexcept = default;

    explicit UniqueModule(HMODULE mod) noexcept : m_mod(mod)
    {
    }

    ~UniqueModule() noexcept
    {
        reset();
    }

    UniqueModule(const UniqueModule&) = delete;
    UniqueModule& operator=(const UniqueModule&) = delete;

    UniqueModule(UniqueModule&& other) noexcept : m_mod(other.release())
    {
    }

    UniqueModule& operator=(UniqueModule&& other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }

    void reset(HMODULE mod = nullptr) noexcept
    {
        if (m_mod == mod)
        {
            return;
        }
        if (m_mod != nullptr)
        {
            FreeLibrary(m_mod);
        }
        m_mod = mod;
    }

    [[nodiscard]] HMODULE release() noexcept
    {
        HMODULE mod = m_mod;
        m_mod = nullptr;
        return mod;
    }

    [[nodiscard]] HMODULE get() const noexcept
    {
        return m_mod;
    }

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return m_mod != nullptr;
    }

private:
    HMODULE m_mod = nullptr;
};

}  // namespace pmc

#endif  // _WIN32
