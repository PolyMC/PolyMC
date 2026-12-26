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
QString stripTrailingSlashes(QString urlStr)
{
    while (urlStr.endsWith(u'/'))
    {
        urlStr.chop(1);
    }
    return urlStr;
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
        qsizetype sepIdx = base.indexOf(u'/');
        for (QChar sep : {u'?', u'#'})
        {
            qsizetype idx = base.indexOf(sep);
            if (idx != -1 && (sepIdx == -1 || idx < sepIdx))
            {
                sepIdx = idx;
            }
        }
        QString hostPart = sepIdx == -1 ? base : base.left(sepIdx);
        QString suffix = sepIdx == -1 ? QString() : base.mid(sepIdx);
        QHostAddress literal;
        if (literal.setAddress(hostPart) &&
            literal.protocol() == QAbstractSocket::IPv6Protocol)
        {
            base = u'[' + hostPart + u']' + suffix;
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
    QNetworkRequest req(url);
    auto* request = new AuthRequest(this);
    connect(request, &AuthRequest::finished, this,
            &AuthlibInjectorStep::onRequestDone);
    request->get(req);
    qCDebug(lcAuth) << "Fetching authlib injector API URL";
}

void AuthlibInjectorStep::onRequestDone(
    QNetworkReply::NetworkError /*error*/, QByteArray /*data*/,
    QList<QNetworkReply::RawHeaderPair> headers)
{
    auto* requestor = qobject_cast<AuthRequest*>(QObject::sender());
    const QUrl effectiveUrl = requestor ? requestor->url() : QUrl();
    if (requestor)
    {
        requestor->deleteLater();
    }

    QByteArray apiLocationHeader;
    bool hasApiLocationHeader = false;
    for (const auto& header : headers)
    {
        if (header.first.compare("x-authlib-injector-api-location",
                                 Qt::CaseInsensitive) == 0)
        {
            apiLocationHeader = header.second;
            hasApiLocationHeader = true;
            break;
        }
    }

    if (hasApiLocationHeader)
    {
        QString authlibInjectorApiLocationHeader =
            QString::fromUtf8(apiLocationHeader).trimmed();
        QUrl headerUrl(authlibInjectorApiLocationHeader);
        QUrl resolvedUrl =
            headerUrl.isValid() ? effectiveUrl.resolved(headerUrl) : QUrl();
        if (!resolvedUrl.isValid() ||
            (resolvedUrl.scheme() != "http"_L1 &&
             resolvedUrl.scheme() != "https"_L1) ||
            resolvedUrl.host().isEmpty())
        {
            qCDebug(lcAuth) << "Invalid Authlib Injector API URL specified by server: "
                     << authlibInjectorApiLocationHeader;
            Q_EMIT finished(AccountTaskState::STATE_FAILED_HARD,
                          tr("Invalid authlib injector API URL"));
        }
        else
        {
            m_data->authlibInjectorApiLocation =
                stripTrailingSlashes(resolvedUrl.toString());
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
