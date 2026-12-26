#include "NetworkModAPI.h"

#include <QUrl>

#include "Application.h"
#include "net/Download.h"

using namespace Qt::StringLiterals;

NetJob::Ptr NetworkModAPI::searchMods(SearchArgs&& args, QByteArray* response,
                                      const QString& caller) const
{
    auto netJob = makeUniqueQObjectPtr<NetJob>(u"%1::Search"_s.arg(caller),
                                               APPLICATION->network());
    auto searchUrl = getModSearchURL(args);

    netJob->addNetAction(
        Net::Download::makeByteArray(QUrl(searchUrl), response));

    return netJob;
}

NetJob::Ptr NetworkModAPI::getVersions(VersionSearchArgs&& args,
                                       QByteArray* response) const
{
    auto netJob = makeUniqueQObjectPtr<NetJob>(
        u"ModVersions(%2)"_s.arg(args.addonId), APPLICATION->network());

    netJob->addNetAction(
        Net::Download::makeByteArray(QUrl(getVersionsURL(args)), response));

    return netJob;
}

NetJob::Ptr NetworkModAPI::getProject(QString addonId,
                                      QByteArray* response) const
{
    auto netJob = makeUniqueQObjectPtr<NetJob>(
        u"%1::GetProject"_s.arg(addonId), APPLICATION->network());
    auto searchUrl = getModInfoURL(addonId);

    netJob->addNetAction(
        Net::Download::makeByteArray(QUrl(searchUrl), response));

    return netJob;
}
