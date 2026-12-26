#include "JavaInstall.h"
#include <MMCStrings.h>

int JavaInstall::compare(const JavaInstall& other) const
{
    const auto arch_compare =
        Strings::naturalCompare(arch, other.arch, Qt::CaseInsensitive);
    if (arch_compare != 0)
    {
        return arch_compare;
    }
    if (other.id < id)
    {
        return -1;
    }
    if (id < other.id)
    {
        return 1;
    }
    return Strings::naturalCompare(path, other.path, Qt::CaseInsensitive);
}
