#include "AuthlibInjectorStep.h"
#include "Logging.h"
#include "minecraft/auth/AuthRequest.h"

#include <QDebug>
#include <QHostAddress>
#include <QNetworkRequest>
#include <QUrl>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
QString stripTrailingSlashes(QString url)
{
    while (url.endsWith(u'/'))
    {
        url.chop(1);
    }
    return url;
}
}  // namespace

AuthlibInjectorStep::AuthlibInjectorStep(AccountDataPtr data)
    : AuthStep(std::move(data))
{
}

AuthlibInjectorStep::~AuthlibInjectorStep() noexcept = default;

QString AuthlibInjectorStep::describe()
{
    return tr("Fetching authlib injector API URL");
}

void AuthlibInjectorStep::perform()
{
    // Default to the same as the base URL
    QString base = m_data->authlibInjectorBaseUrl.trimmed();
    QUrl url(base);
    if (url.scheme() != "http"_L1 && url.scheme() != "https"_L1)
    {
        qsizetype separator_index = base.indexOf(u'/');
        for (const QChar separator : {u'?', u'#'})
        {
            const qsizetype index = base.indexOf(separator);
            if (index != -1 &&
                (separator_index == -1 || index < separator_index))
            {
                separator_index = index;
            }
        }
        const QString host_part =
            separator_index == -1 ? base : base.left(separator_index);
        const QString suffix =
            separator_index == -1 ? QString() : base.mid(separator_index);
        QHostAddress literal;
        if (literal.setAddress(host_part) &&
            literal.protocol() == QAbstractSocket::IPv6Protocol)
        {
            base = u'[' + host_part + u']' + suffix;
        }
        url = QUrl(u"https://"_s + base);
    }
    qCDebug(lcAuth) << url << url.toString() << url.isLocalFile();
    if (!url.isValid() || url.host().isEmpty())
    {
        Q_EMIT finished(AccountTaskState::STATE_FAILED_HARD,
                        tr("Invalid authlib injector API URL"));
        return;
    }

    m_data->authlibInjectorApiLocation = stripTrailingSlashes(url.toString());
    const QNetworkRequest network_request(url);
    auto* request = new AuthRequest(this);
    connect(request, &AuthRequest::finished, this,
            &AuthlibInjectorStep::onRequestDone);
    request->get(network_request);
    qCDebug(lcAuth) << "Fetching authlib injector API URL";
}

void AuthlibInjectorStep::onRequestDone(
    QNetworkReply::NetworkError /*error*/, QByteArray /*data*/,
    QList<QNetworkReply::RawHeaderPair> headers)
{
    auto* requestor = qobject_cast<AuthRequest*>(QObject::sender());
    const QUrl effective_url = requestor ? requestor->url() : QUrl();
    if (requestor)
    {
        requestor->deleteLater();
    }

    QByteArray api_location_header;
    bool has_api_location_header = false;
    for (const auto& header : headers)
    {
        if (header.first.compare("x-authlib-injector-api-location",
                                 Qt::CaseInsensitive) == 0)
        {
            api_location_header = header.second;
            has_api_location_header = true;
            break;
        }
    }

    if (has_api_location_header)
    {
        const QString api_location_value =
            QString::fromUtf8(api_location_header).trimmed();
        const QUrl header_url(api_location_value);
        const QUrl resolved_url =
            header_url.isValid() ? effective_url.resolved(header_url) : QUrl();
        if (!resolved_url.isValid() ||
            (resolved_url.scheme() != "http"_L1 &&
             resolved_url.scheme() != "https"_L1) ||
            resolved_url.host().isEmpty())
        {
            qCDebug(lcAuth)
                << "Invalid Authlib Injector API URL specified by server: "
                << api_location_value;
            Q_EMIT finished(AccountTaskState::STATE_FAILED_HARD,
                            tr("Invalid authlib injector API URL"));
        }
        else
        {
            m_data->authlibInjectorApiLocation =
                stripTrailingSlashes(resolved_url.toString());
            qCDebug(lcAuth) << "Authlib injector API URL: "
                            << m_data->authlibInjectorApiLocation;
            Q_EMIT finished(AccountTaskState::STATE_WORKING,
                            tr("Fetched authlib injector API URL"));
        }
    }
    else
    {
        qCDebug(lcAuth) << "Authlib injector API URL not found";
        Q_EMIT finished(AccountTaskState::STATE_WORKING,
                        tr("Authlib injector API URL not found, defaulting to "
                           "the supplied base URL"));
    }
}

#include "moc_AuthlibInjectorStep.cpp"
