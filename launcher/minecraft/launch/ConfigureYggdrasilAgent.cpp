// SPDX-License-Identifier: GPL-3.0-only

#include "ConfigureYggdrasilAgent.h"
#include "Logging.h"

#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <Qt>
#include <utility>

#include "LauncherServices.h"
#include "FileSystem.h"
#include "net/ChecksumValidator.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

namespace
{
const QString g_yggdrasil_last_agent_file = u"last-agent.txt"_s;

Result<QJsonObject> parseAgentJson(const QByteArray& data)
{
    QJsonParseError parse_error;
    const auto doc = QJsonDocument::fromJson(data, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        return Unexpected(parse_error.errorString());
    }
    if (!doc.isObject())
    {
        return Unexpected(u"Agent JSON root is not an object."_s);
    }
    return doc.object();
}
}  // namespace

ConfigureYggdrasilAgent::ConfigureYggdrasilAgent(LaunchTask* parent, Kind kind,
                                                 QString server,
                                                 QString* argument)
    : LaunchStep(parent),
      m_kind(kind),
      m_javaagent_arg(argument),
      m_yggdrasil_base_url(std::move(server))
{
}

QString ConfigureYggdrasilAgent::agentName() const
{
    return m_kind == Kind::Loki ? u"Loki"_s : u"authlib-injector"_s;
}

QString ConfigureYggdrasilAgent::cacheBase() const
{
    return m_kind == Kind::Loki ? u"loki"_s : u"authlibinjector"_s;
}

QList<ConfigureYggdrasilAgent::Source> ConfigureYggdrasilAgent::sources() const
{
    QList<Source> list;
    const QUrl meta = metaUrlOverride();
    if (m_kind == Kind::Loki)
    {
        if (!meta.isEmpty())
        {
            list.append({true, meta.resolved(QUrl(u"org.unmojang.loki/"_s)),
                         u"override/"_s});
        }
        list.append(
            {true, QUrl(u"https://meta.unmojang.org/v1/org.unmojang.loki/"_s),
             u""_s});
        return list;
    }

    if (!meta.isEmpty())
    {
        list.append({true, meta.resolved(QUrl(u"moe.yushi.authlibinjector/"_s)),
                     u"override/"_s});
    }
    list.append(
        {false,
         QUrl(u"https://authlib-injector.yushi.moe/artifact/latest.json"_s),
         u""_s});
    return list;
}

void ConfigureYggdrasilAgent::executeTask()
{
    m_sources = sources();
    m_source_index = 0;
    m_errors.clear();
    trySource();
}

QUrl ConfigureYggdrasilAgent::metaUrlOverride()
{
    QUrl url(LAUNCHER_SERVICES->settings()->get(u"MetaURLOverride"_s).toString());
    if (!url.isEmpty() && !url.path().endsWith(u'/'))
    {
        url.setPath(url.path() + u'/');
    }
    return url;
}

void ConfigureYggdrasilAgent::trySource()
{
    if (m_source_index >= m_sources.size())
    {
        useLastJar();
        return;
    }

    const auto& source = m_sources.at(m_source_index);
    m_version.clear();
    if (source.component)
    {
        m_entry = LAUNCHER_SERVICES->metacache()->resolveEntry(
            cacheBase(), source.cache_prefix + u"index.json"_s);
        m_entry->setStale(true);
        startDownload(u"Download %1 index.json"_s.arg(agentName()),
                      Net::Request::makeCached(
                          source.url.resolved(QUrl(u"index.json"_s)), m_entry),
                      &ConfigureYggdrasilAgent::indexDownloaded);
    }
    else
    {
        m_entry = LAUNCHER_SERVICES->metacache()->resolveEntry(
            cacheBase(), source.cache_prefix + u"latest.json"_s);
        m_entry->setStale(true);
        startDownload(u"Download %1 latest.json"_s.arg(agentName()),
                      Net::Request::makeCached(source.url, m_entry),
                      &ConfigureYggdrasilAgent::latestDownloaded);
    }
}

void ConfigureYggdrasilAgent::startDownload(
    const QString& name, Net::Request::Ptr download,
    void (ConfigureYggdrasilAgent::*next)())
{
    m_next = next;
    m_job = std::make_unique<NetJob>(name, LAUNCHER_SERVICES->network());
    m_job->addNetAction(std::move(download));
    connect(m_job.get(), &NetJob::succeeded, this,
            &ConfigureYggdrasilAgent::jobSucceeded, Qt::QueuedConnection);
    connect(m_job.get(), &NetJob::failed, this,
            &ConfigureYggdrasilAgent::sourceFailed, Qt::QueuedConnection);
    m_job->start();
}

void ConfigureYggdrasilAgent::jobSucceeded()
{
    (this->*m_next)();
}

void ConfigureYggdrasilAgent::sourceFailed(QString reason)
{
    const auto url = m_sources.at(m_source_index).url.toString();
    qCWarning(lcLaunch) << "Couldn't get" << agentName() << "from" << url << ":"
                        << reason;
    m_errors.append(u"%1: %2"_s.arg(url, reason));
    m_source_index++;
    trySource();
}

Result<QByteArray> ConfigureYggdrasilAgent::readEntry() const
{
    return FS::read(m_entry->getFullPath());
}

void ConfigureYggdrasilAgent::indexDownloaded()
{
    const auto raw = readEntry();
    if (!raw)
    {
        sourceFailed(raw.error());
        return;
    }
    const auto parsed = parseAgentJson(raw.value());
    if (!parsed)
    {
        sourceFailed(parsed.error());
        return;
    }
    const auto versions = parsed.value().value("versions"_L1).toArray();
    if (versions.isEmpty())
    {
        sourceFailed(u"The index lists no versions"_s);
        return;
    }

    for (const auto& value : versions)
    {
        const auto version = value.toObject();
        if (version.value("recommended"_L1).toBool())
        {
            m_version = version.value("version"_L1).toString();
            break;
        }
    }
    if (m_version.isEmpty())
    {
        m_version = versions.first().toObject().value("version"_L1).toString();
    }
    if (!FS::isSafeFileName(m_version))
    {
        sourceFailed(u"Invalid agent version"_s);
        return;
    }

    const auto& source = m_sources.at(m_source_index);
    m_entry = LAUNCHER_SERVICES->metacache()->resolveEntry(
        cacheBase(), source.cache_prefix + m_version + u".json"_s);
    startDownload(
        u"Download %1 version json"_s.arg(agentName()),
        Net::Request::makeCached(
            source.url.resolved(QUrl(m_version + u".json"_s)), m_entry),
        &ConfigureYggdrasilAgent::versionDownloaded);
}

void ConfigureYggdrasilAgent::versionDownloaded()
{
    const auto raw = readEntry();
    if (!raw)
    {
        sourceFailed(raw.error());
        return;
    }
    const auto parsed = parseAgentJson(raw.value());
    if (!parsed)
    {
        sourceFailed(parsed.error());
        return;
    }
    const auto agents = parsed.value().value("+agents"_L1).toArray();
    if (agents.isEmpty())
    {
        sourceFailed(u"The version lists no agent"_s);
        return;
    }

    const auto agent = agents.first().toObject();
    const auto artifact =
        agent.value("downloads"_L1).toObject().value("artifact"_L1).toObject();
    auto url = artifact.value("url"_L1).toString();
    if (url.isEmpty())
    {
        url = agent.value("MMC-absoluteUrl"_L1).toString();
    }
    if (url.isEmpty())
    {
        url = agent.value("url"_L1).toString();
    }
    if (url.isEmpty())
    {
        sourceFailed(u"The agent has no download URL"_s);
        return;
    }
    downloadJar(
        QUrl(url), QCryptographicHash::Sha1,
        QByteArray::fromHex(artifact.value("sha1"_L1).toString().toLatin1()));
}

void ConfigureYggdrasilAgent::latestDownloaded()
{
    const auto raw = readEntry();
    if (!raw)
    {
        sourceFailed(raw.error());
        return;
    }
    const auto parsed = parseAgentJson(raw.value());
    if (!parsed)
    {
        sourceFailed(parsed.error());
        return;
    }
    const QJsonObject& latest = parsed.value();
    const auto url = latest.value("download_url"_L1).toString();
    const auto sha256 =
        latest.value("checksums"_L1).toObject().value("sha256"_L1).toString();
    if (url.isEmpty() || sha256.isEmpty())
    {
        sourceFailed(u"The download URL or checksum is missing"_s);
        return;
    }
    downloadJar(QUrl(url), QCryptographicHash::Sha256,
                QByteArray::fromHex(sha256.toLatin1()));
}

void ConfigureYggdrasilAgent::downloadJar(
    const QUrl& url, QCryptographicHash::Algorithm algorithm,
    const QByteArray& checksum)
{
    auto filename = QFileInfo(url.path()).fileName();
    if (!FS::isSafeFileName(filename))
    {
        filename = m_version.isEmpty()
                       ? agentName() + u".jar"_s
                       : u"%1-%2.jar"_s.arg(agentName(), m_version);
    }
    m_entry = LAUNCHER_SERVICES->metacache()->resolveEntry(cacheBase(), filename);
    auto download = Net::Request::makeCached(
        url, m_entry, Net::Request::Option::MakeEternal);
    if (!checksum.isEmpty())
    {
        download->addValidator(new Net::ChecksumValidator(algorithm, checksum));
    }
    startDownload(u"Download %1 java agent"_s.arg(agentName()),
                  std::move(download), &ConfigureYggdrasilAgent::jarDownloaded);
}

void ConfigureYggdrasilAgent::jarDownloaded()
{
    const auto path = m_entry->getFullPath();
    if (const auto res = FS::write(
            FS::pathCombine(LAUNCHER_SERVICES->metacache()->getBasePath(cacheBase()),
                            g_yggdrasil_last_agent_file),
            QFileInfo(path).fileName().toUtf8());
        !res)
    {
        qCWarning(lcLaunch) << "Couldn't remember the" << agentName()
                            << "jar:" << res.error();
    }
    configure(path);
}

void ConfigureYggdrasilAgent::useLastJar()
{
    const auto base = LAUNCHER_SERVICES->metacache()->getBasePath(cacheBase());
    QString filename;
    QFile last(FS::pathCombine(base, g_yggdrasil_last_agent_file));
    if (last.open(QIODevice::ReadOnly))
    {
        filename =
            QFileInfo(QString::fromUtf8(last.readAll()).trimmed()).fileName();
    }

    const auto path = FS::pathCombine(base, filename);
    if (FS::isSafeFileName(filename) && QFileInfo(path).size() > 0)
    {
        qCWarning(lcLaunch)
            << "No source of" << agentName()
            << "could be reached, using the jar of an earlier launch:" << path;
        Q_EMIT logLine(
            u"Failed to download %1, using the copy from a previous launch.\n"_s
                .arg(agentName()),
            MessageLevel::Warning);
        configure(path);
        return;
    }
    const auto reason =
        u"Failed to download %1:\n%2"_s.arg(agentName(), m_errors.join(u"\n"_s));
    Q_EMIT logLine(reason, MessageLevel::Error);
    emitFailed(reason);
}

void ConfigureYggdrasilAgent::configure(const QString& path)
{
    qCDebug(lcLaunch) << "Configured" << agentName() << "agent:" << path;
    *m_javaagent_arg = u"%1=%2"_s.arg(path, m_yggdrasil_base_url);
    emitSucceeded();
}

#include "moc_ConfigureYggdrasilAgent.cpp"
