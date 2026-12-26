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

#include "Application.h"
#include "FileSystem.h"
#include "net/ChecksumValidator.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

namespace
{
// Names the jar of the last launch that got one, for when no source can be
// reached
const QString g_yggdrasil_last_agent_file = u"last-agent.txt"_s;

bool isSafeAgentFileName(const QString& name)
{
    return FS::isSafeFileName(name);
}

QJsonObject parseAgentJson(const QByteArray& data, QString& error)
{
    QJsonParseError parse_error;
    const auto doc = QJsonDocument::fromJson(data, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !doc.isObject())
    {
        error = parse_error.errorString();
        return {};
    }
    return doc.object();
}
}  // namespace

ConfigureYggdrasilAgent::ConfigureYggdrasilAgent(LaunchTask* parent,
                                                 QString server,
                                                 QString* argument)
    : LaunchStep(parent),
      m_javaagent_arg(argument),
      m_yggdrasil_base_url(std::move(server))
{
}

void ConfigureYggdrasilAgent::executeTask()
{
    m_sources = sources();
    m_source_index = 0;
    m_errors.clear();
    trySource();
}

void ConfigureYggdrasilAgent::finalize()
{
}

QUrl ConfigureYggdrasilAgent::metaUrlOverride()
{
    QUrl url(APPLICATION->settings()->get(u"MetaURLOverride"_s).toString());
    // Component folders are resolved against it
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
    // The index and latest.json say which jar is current, so they are always
    // asked for again
    if (source.component)
    {
        m_entry = APPLICATION->metacache()->resolveEntry(
            cacheBase(), source.cachePrefix + u"index.json"_s);
        m_entry->setStale(true);
        startDownload(u"Download %1 index.json"_s.arg(agentName()),
                      Net::Download::makeCached(
                          source.url.resolved(QUrl(u"index.json"_s)), m_entry),
                      &ConfigureYggdrasilAgent::indexDownloaded);
    }
    else
    {
        m_entry = APPLICATION->metacache()->resolveEntry(
            cacheBase(), source.cachePrefix + u"latest.json"_s);
        m_entry->setStale(true);
        startDownload(u"Download %1 latest.json"_s.arg(agentName()),
                      Net::Download::makeCached(source.url, m_entry),
                      &ConfigureYggdrasilAgent::latestDownloaded);
    }
}

void ConfigureYggdrasilAgent::startDownload(
    const QString& name, Net::Download::Ptr download,
    void (ConfigureYggdrasilAgent::*next)())
{
    m_next = next;
    m_job = std::make_unique<NetJob>(name, APPLICATION->network());
    m_job->addNetAction(std::move(download));
    // Queued, because the next step replaces the job, which must not happen
    // while it is still emitting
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

QByteArray ConfigureYggdrasilAgent::readEntry() const
{
    QFile file(m_entry->getFullPath());
    if (!file.open(QIODevice::ReadOnly))
    {
        return {};
    }
    return file.readAll();
}

void ConfigureYggdrasilAgent::indexDownloaded()
{
    QString error;
    const auto versions =
        parseAgentJson(readEntry(), error).value("versions"_L1).toArray();
    if (versions.isEmpty())
    {
        sourceFailed(error.isEmpty() ? u"The index lists no versions"_s
                                     : error);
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
        // Newest first
        m_version = versions.first().toObject().value("version"_L1).toString();
    }
    if (!isSafeAgentFileName(m_version))
    {
        sourceFailed(u"Invalid agent version"_s);
        return;
    }

    const auto& source = m_sources.at(m_source_index);
    m_entry = APPLICATION->metacache()->resolveEntry(
        cacheBase(), source.cachePrefix + m_version + u".json"_s);
    startDownload(u"Download %1 version json"_s.arg(agentName()),
                  Net::Download::makeCached(
                      source.url.resolved(QUrl(m_version + u".json"_s)), m_entry),
                  &ConfigureYggdrasilAgent::versionDownloaded);
}

void ConfigureYggdrasilAgent::versionDownloaded()
{
    QString error;
    const auto agents =
        parseAgentJson(readEntry(), error).value("+agents"_L1).toArray();
    if (agents.isEmpty())
    {
        sourceFailed(error.isEmpty() ? u"The version lists no agent"_s
                                     : error);
        return;
    }

    // Mirrors may give the jar as a library download with a checksum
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
    QString error;
    const auto latest = parseAgentJson(readEntry(), error);
    const auto url = latest.value("download_url"_L1).toString();
    const auto sha256 =
        latest.value("checksums"_L1).toObject().value("sha256"_L1).toString();
    if (url.isEmpty() || sha256.isEmpty())
    {
        sourceFailed(error.isEmpty()
                         ? u"The download URL or checksum is missing"_s
                         : error);
        return;
    }
    downloadJar(QUrl(url), QCryptographicHash::Sha256,
                QByteArray::fromHex(sha256.toLatin1()));
}

void ConfigureYggdrasilAgent::downloadJar(
    const QUrl& url, QCryptographicHash::Algorithm algorithm,
    const QByteArray& checksum)
{
    // Every source names the jar the same, so a jar cached from one is reused
    // for the others
    auto filename = QFileInfo(url.path()).fileName();
    if (!isSafeAgentFileName(filename))
    {
        filename = m_version.isEmpty()
                       ? agentName() + u".jar"_s
                       : u"%1-%2.jar"_s.arg(agentName(), m_version);
    }
    m_entry = APPLICATION->metacache()->resolveEntry(cacheBase(), filename);
    auto download = Net::Download::makeCached(
        url, m_entry, Net::Download::Option::MakeEternal);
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
            FS::pathCombine(APPLICATION->metacache()->getBasePath(cacheBase()),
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
    const auto base = APPLICATION->metacache()->getBasePath(cacheBase());
    QString filename;
    QFile last(FS::pathCombine(base, g_yggdrasil_last_agent_file));
    if (last.open(QIODevice::ReadOnly))
    {
        filename =
            QFileInfo(QString::fromUtf8(last.readAll()).trimmed()).fileName();
    }

    const auto path = FS::pathCombine(base, filename);
    if (isSafeAgentFileName(filename) && QFileInfo(path).size() > 0)
    {
        qCWarning(lcLaunch) << "No source of" << agentName()
                   << "could be reached, using the jar of an earlier launch:"
                   << path;
        Q_EMIT logLine(tr("Failed to download %1, using the copy from a "
                        "previous launch.\n")
                         .arg(agentName()),
                     MessageLevel::Warning);
        configure(path);
        return;
    }
    const auto reason =
        tr("Failed to download %1:\n%2").arg(agentName(), m_errors.join(u"\n"_s));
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
