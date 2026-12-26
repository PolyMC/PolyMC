#include "ConfigureAuthlibInjector.h"

#include <QUrl>
#include <utility>

using namespace Qt::StringLiterals;

ConfigureAuthlibInjector::ConfigureAuthlibInjector(LaunchTask* parent,
                                                   QString server,
                                                   QString* argument)
    : ConfigureYggdrasilAgent(parent, std::move(server), argument)
{
}

QList<ConfigureYggdrasilAgent::Source> ConfigureAuthlibInjector::sources() const
{
    QList<Source> list;
    // A metadata server the user set, like an offline mirror, comes first. It
    // lists authlib-injector as a component, like Fjord Launcher's does.
    auto meta = metaUrlOverride();
    if (!meta.isEmpty())
    {
        list.append({true, meta.resolved(QUrl(u"moe.yushi.authlibinjector/"_s)),
                     u"override/"_s});
    }
    list.append(
        {false, QUrl(u"https://authlib-injector.yushi.moe/artifact/latest.json"_s),
         u""_s});
    return list;
}

#include "moc_ConfigureAuthlibInjector.cpp"
