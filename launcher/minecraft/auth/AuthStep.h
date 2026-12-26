#pragma once
#include <QObject>
#include <QString>
#include <QUrl>

#include "QObjectPtr.h"
#include "minecraft/auth/AccountData.h"
#include "AccountTask.h"

class AuthStep : public QObject
{
    Q_OBJECT

public:
    using Ptr = unique_qobject_ptr<AuthStep>;

public:
    explicit AuthStep(AccountDataPtr data);
    virtual ~AuthStep() noexcept;

    virtual QString describe() = 0;

public Q_SLOTS:
    virtual void perform() = 0;
    virtual void abort();

Q_SIGNALS:
    void finished(AccountTaskState resultingState, QString message);
    void showVerificationUriAndCode(const QUrl& uri, const QString& code,
                                    int expiresIn);
    void hideVerificationUriAndCode();

protected:
    AccountDataPtr m_data;
};
