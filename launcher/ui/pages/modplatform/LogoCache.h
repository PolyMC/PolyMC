#pragma once

#include <QHash>
#include <QIcon>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>

class NetJob;

class LogoCache : public QObject
{
    Q_OBJECT

public:
    enum class Skip
    {
        Nothing,
        EmptyUrl,
        NullName
    };

    LogoCache(QString base, QString job, QString placeholder, Skip skip,
              QObject* parent);
    ~LogoCache() override;

    QIcon icon(const QString& name, const QString& url);
    QString path(const QString& name, const QString& url);

signals:
    void logoLoaded(const QString& name);

private:
    struct PendingLogo
    {
        NetJob* job = nullptr;
        QString name;
        QString file;
    };

    bool skips(const QString& name, const QString& url) const;
    void request(const QString& name, const QString& url);
    void onDownloaded();
    void onFailed();
    void onJobDestroyed(QObject* obj);

    QString m_base;
    QString m_job;
    QString m_placeholder;
    Skip m_skip;
    QMap<QString, QIcon> m_icons;
    QHash<QObject*, PendingLogo> m_pending;
    QStringList m_loading;
    QStringList m_failed;
};
