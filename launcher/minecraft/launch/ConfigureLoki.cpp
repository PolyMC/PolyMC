#include "ConfigureLoki.h"

#include <QUrl>
#include <utility>

using namespace Qt::StringLiterals;

ConfigureLoki::ConfigureLoki(LaunchTask* parent, QString server,
                             QString* argument)
    : ConfigureYggdrasilAgent(parent, std::move(server), argument)
{
}

QList<ConfigureYggdrasilAgent::Source> ConfigureLoki::sources() const
{
    QList<Source> list;
    // A metadata server the user set, like an offline mirror, comes first
    auto meta = metaUrlOverride();
    if (!meta.isEmpty())
    {
        list.append(
            {true, meta.resolved(QUrl(u"org.unmojang.loki/"_s)), u"override/"_s});
    }
    list.append(
        {true, QUrl(u"https://meta.unmojang.org/v1/org.unmojang.loki/"_s), u""_s});
    return list;
}

#include "moc_ConfigureLoki.cpp"
