#include "NetworkModAPI.h"

#include <QUrl>

#include "Application.h"
#include "net/Download.h"

using namespace Qt::StringLiterals;

NetJob::Ptr NetworkModAPI::searchMods(SearchArgs&& args, QByteArray* response,
                                      const QString& caller) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(u"%1::Search"_s.arg(caller),
                                                APPLICATION->network());
    const auto search_url = getModSearchURL(args);

    net_job->addNetAction(
        Net::Download::makeByteArray(QUrl(search_url), response));

    return net_job;
}

NetJob::Ptr NetworkModAPI::getVersions(VersionSearchArgs&& args,
                                       QByteArray* response) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(
        u"ModVersions(%1)"_s.arg(args.addonId), APPLICATION->network());

    net_job->addNetAction(
        Net::Download::makeByteArray(QUrl(getVersionsURL(args)), response));

    return net_job;
}

NetJob::Ptr NetworkModAPI::getProject(QString id, QByteArray* response) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(u"%1::GetProject"_s.arg(id),
                                                APPLICATION->network());
    const auto info_url = getModInfoURL(id);

    net_job->addNetAction(
        Net::Download::makeByteArray(QUrl(info_url), response));

    return net_job;
}
