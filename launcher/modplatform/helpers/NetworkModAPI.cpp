#include "NetworkModAPI.h"

#include <QUrl>

#include "LauncherServices.h"
#include "net/Request.h"

using namespace Qt::StringLiterals;

NetJob::Ptr NetworkModAPI::searchMods(SearchArgs&& args,
                                      const QString& caller) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(u"%1::Search"_s.arg(caller),
                                                LAUNCHER_SERVICES->network());
    const auto search_url = getModSearchURL(args);

    net_job->addNetAction(Net::Request::makeByteArray(QUrl(search_url)));

    return net_job;
}

NetJob::Ptr NetworkModAPI::getVersions(VersionSearchArgs&& args) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(
        u"ModVersions(%1)"_s.arg(args.addonId), LAUNCHER_SERVICES->network());

    net_job->addNetAction(
        Net::Request::makeByteArray(QUrl(getVersionsURL(args))));

    return net_job;
}

NetJob::Ptr NetworkModAPI::getProject(QString id) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(u"%1::GetProject"_s.arg(id),
                                                LAUNCHER_SERVICES->network());
    const auto info_url = getModInfoURL(id);

    net_job->addNetAction(Net::Request::makeByteArray(QUrl(info_url)));

    return net_job;
}
