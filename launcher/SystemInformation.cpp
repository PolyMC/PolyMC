#include "SystemInformation.h"

#include <QtSystemDetection>
#include <QOperatingSystemVersion>
#include <QSysInfo>
#include <QVersionNumber>

#if defined(Q_OS_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

#if defined(Q_OS_LINUX)
#include <sys/sysinfo.h>
#endif

#if defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
#include <sys/types.h>
#include <sys/sysctl.h>
#endif

#if defined(Q_OS_MACOS)
#include <sys/sysctl.h>
#endif

#if defined(Q_OS_HAIKU)
#include <OS.h>
#endif

#if defined(Q_OS_NETBSD)
#include <sys/param.h>
#include <sys/sysctl.h>
#elif !defined(Q_OS_WIN32) && !defined(Q_OS_LINUX) && !defined(Q_OS_FREEBSD) && \
    !defined(Q_OS_OPENBSD) && !defined(Q_OS_MACOS) && !defined(Q_OS_HAIKU) &&  \
    defined(Q_OS_UNIX)
#include <unistd.h>
#endif

///////////////////////////////////////////////////////////////////////////////


// Used on all except Windows and Haiku
#if !defined(Q_OS_WIN32) && !defined(Q_OS_HAIKU)
static SystemInformation::KernelInfo kernelVersionFromUname()
{
    const QVersionNumber version =
        QVersionNumber::fromString(QSysInfo::kernelVersion());

    SystemInformation::KernelInfo info{};
    info.majorVersion = static_cast<uint32_t>(version.segmentAt(0));
    info.minorVersion = static_cast<uint32_t>(version.segmentAt(1));
    info.patchVersion = static_cast<uint32_t>(version.segmentAt(2));
    return info;
}
#endif

#if defined(Q_OS_WIN32)
uint64_t SystemInformation::getSystemMemoryInBytes()
{
    MEMORYSTATUSEX memory_status{};
    memory_status.dwLength = sizeof(memory_status);

    if (!GlobalMemoryStatusEx(&memory_status))
    {
        return 0ull;
    }

    return static_cast<uint64_t>(memory_status.ullTotalPhys);
}

SystemInformation::KernelInfo SystemInformation::getKernelInfo()
{
    KernelInfo info{};

    // Qt reads using RtlGetVersion
    const QOperatingSystemVersion version = QOperatingSystemVersion::current();
    info.majorVersion = static_cast<uint32_t>(version.majorVersion());
    info.minorVersion = static_cast<uint32_t>(version.minorVersion());
    info.buildVersion = static_cast<uint32_t>(version.microVersion());

    return info;
}
#elif defined(Q_OS_LINUX)
uint64_t SystemInformation::getSystemMemoryInBytes()
{
    struct sysinfo system_info;

    if (sysinfo(&system_info) == -1)
    {
        return 0ull;
    }

    const uint64_t total_ram = system_info.totalram;
    return total_ram * system_info.mem_unit;
}

SystemInformation::KernelInfo SystemInformation::getKernelInfo()
{
    return kernelVersionFromUname();
}
#elif defined(Q_OS_FREEBSD)
uint64_t SystemInformation::getSystemMemoryInBytes()
{
    int mib[2] = {CTL_HW, HW_PHYSMEM};
    unsigned long result = 0;

    size_t length = sizeof(result);

    if (sysctl(mib, 2, &result, &length, nullptr, 0) == -1 ||
        length != sizeof(result))
    {
        return 0ull;
    }

    return static_cast<uint64_t>(result);
}

SystemInformation::KernelInfo SystemInformation::getKernelInfo()
{
    KernelInfo info = kernelVersionFromUname();

    const QString kernel_ver = QSysInfo::kernelVersion();
    const qsizetype patch_pos = kernel_ver.indexOf(QLatin1StringView("-p"));
    info.patchVersion = patch_pos >= 0
                            ? QStringView(kernel_ver).sliced(patch_pos + 2).toUInt()
                            : 0;

    return info;
}
#elif defined(Q_OS_OPENBSD)
uint64_t SystemInformation::getSystemMemoryInBytes()
{
    int mib[2] = {CTL_HW, HW_PHYSMEM64};
    int64_t result = 0;

    size_t length = sizeof(result);

    if (sysctl(mib, 2, &result, &length, nullptr, 0) == -1 ||
        length != sizeof(result))
    {
        return 0ull;
    }

    return static_cast<uint64_t>(result);
}

SystemInformation::KernelInfo SystemInformation::getKernelInfo()
{
    return kernelVersionFromUname();
}
#elif defined(Q_OS_MACOS)
uint64_t SystemInformation::getSystemMemoryInBytes()
{
    uint64_t result = 0;
    size_t length = sizeof(result);

    if (sysctlbyname("hw.memsize", &result, &length, nullptr, 0))
    {
        return 0ull;
    }

    return result;
}

SystemInformation::KernelInfo SystemInformation::getKernelInfo()
{
    return kernelVersionFromUname();
}
#elif defined(Q_OS_HAIKU)
uint64_t SystemInformation::getSystemMemoryInBytes()
{
    system_info info;

    if (get_system_info(&info) != B_OK)
    {
        return 0ull;
    }

    return static_cast<uint64_t>(info.max_pages) * B_PAGE_SIZE;
}

SystemInformation::KernelInfo SystemInformation::getKernelInfo()
{
    KernelInfo info{};

    system_info sys_info;
    if (get_system_info(&sys_info) != B_OK)
    {
        return info;
    }

    const uint64_t version = static_cast<uint64_t>(sys_info.kernel_version);
    info.majorVersion = static_cast<uint32_t>((version >> 16) & 0xFFFF);
    info.minorVersion = static_cast<uint32_t>((version >> 8) & 0xFF);
    info.patchVersion = static_cast<uint32_t>(version & 0xFF);

    return info;
}
#elif defined(Q_OS_NETBSD)
uint64_t SystemInformation::getSystemMemoryInBytes()
{
    int mib[2] = {CTL_HW, HW_PHYSMEM64};
    uint64_t result = 0;

    size_t length = sizeof(result);

    if (sysctl(mib, 2, &result, &length, nullptr, 0) == -1 ||
        length != sizeof(result))
    {
        return 0ull;
    }

    return result;
}

SystemInformation::KernelInfo SystemInformation::getKernelInfo()
{
    return kernelVersionFromUname();
}
#else
uint64_t SystemInformation::getSystemMemoryInBytes()
{
#if defined(Q_OS_UNIX) && defined(_SC_PHYS_PAGES) && defined(_SC_PAGESIZE)
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long page_size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && page_size > 0)
    {
        return static_cast<uint64_t>(pages) * static_cast<uint64_t>(page_size);
    }
#endif
    return 0ull;
}

SystemInformation::KernelInfo SystemInformation::getKernelInfo()
{
    return kernelVersionFromUname();
}
#endif

///////////////////////////////////////////////////////////////////////////////

uint64_t SystemInformation::getSystemMemoryInMiB()
{
    constexpr uint64_t mebibyte = 1024 * 1024;

    return getSystemMemoryInBytes() / mebibyte;
}
