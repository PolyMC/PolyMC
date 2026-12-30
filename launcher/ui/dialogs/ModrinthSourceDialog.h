// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDialog>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <pmc/Result.h>
#include "modplatform/modrinth/ModrinthSource.h"

class QLabel;
class QLineEdit;
class QNetworkReply;
class QUrl;

// Adds or edits a Modrinth-compatible source, and tests it
class ModrinthSourceDialog : public QDialog
{
    Q_OBJECT

public:
    // others are the API URLs of the other sources, which can't be reused
    ModrinthSourceDialog(QWidget* parent, const Modrinth::Source& source,
                         QStringList others);
    ~ModrinthSourceDialog() override;

    // The source as entered, with normalized URLs
    Modrinth::Source source() const;

public Q_SLOTS:
    void accept() override;

private:
    // Validates the entered source for saving (or testing if not saving).
    [[nodiscard]] Result<Modrinth::Source> validatedSource(bool saving) const;

    void test();
    void onSearchFinished();
    void onUserFinished();
    void stopTest();
    QNetworkReply* get(const QUrl& url, const QString& token);

    QLineEdit* m_name;
    QLineEdit* m_api_url;
    QLineEdit* m_website;
    QLineEdit* m_token;
    QLabel* m_test_result;

    QStringList m_others;

    QPointer<QNetworkReply> m_search_reply;
    QPointer<QNetworkReply> m_user_reply;
    Modrinth::Source m_tested_source;
    QString m_search_result;
};
