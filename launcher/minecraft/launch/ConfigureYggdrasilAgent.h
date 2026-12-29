// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <memory>

#include "launch/LaunchStep.h"
#include "net/Download.h"
#include "net/HttpMetaCache.h"
#include "net/NetJob.h"

// Gets the Java agent that makes the game use a custom auth server
// (authlib-injector or Loki) and sets its -javaagent argument. Sources are
// tried in order; when none can be reached, the jar from the last launch that
// got one is reused so launching works offline.
class ConfigureYggdrasilAgent final : public LaunchStep
{
    Q_OBJECT
public:
    enum class Kind
    {
        AuthlibInjector,
        Loki,
    };

    ConfigureYggdrasilAgent(LaunchTask* parent, Kind kind, QString server,
                            QString* argument);

    void executeTask() override;
    bool canAbort() const override
    {
        return false;
    }

private:
    struct Source
    {
        bool component = true;
        QUrl url;
        QString cache_prefix;
    };

    [[nodiscard]] QString agentName() const;
    [[nodiscard]] QString cacheBase() const;
    [[nodiscard]] QList<Source> sources() const;
    static QUrl metaUrlOverride();

    void trySource();
    void sourceFailed(QString reason);
    void jobSucceeded();
    void indexDownloaded();
    void versionDownloaded();
    void latestDownloaded();
    void downloadJar(const QUrl& url, QCryptographicHash::Algorithm algorithm,
                     const QByteArray& checksum);
    void jarDownloaded();
    void useLastJar();
    void configure(const QString& path);
    void startDownload(const QString& name, Net::Download::Ptr download,
                       void (ConfigureYggdrasilAgent::*next)());
    [[nodiscard]] Result<QByteArray> readEntry() const;

    Kind m_kind;
    QList<Source> m_sources;
    int m_source_index = 0;
    QStringList m_errors;
    std::unique_ptr<NetJob> m_job;
    void (ConfigureYggdrasilAgent::*m_next)() = nullptr;
    MetaEntryPtr m_entry;
    QString m_version;
    QString* m_javaagent_arg = nullptr;
    QString m_yggdrasil_base_url;
};
