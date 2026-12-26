#pragma once

#include <QDialog>
#include <QHash>
#include <QList>
#include <QString>

#include "news/NewsEntry.h"

namespace Ui
{
class NewsDialog;
}

class NewsDialog : public QDialog
{
    Q_OBJECT

public:
    NewsDialog(const QList<NewsEntry>& entries, QWidget* parent = nullptr);
    ~NewsDialog();

public Q_SLOTS:
    void toggleArticleList();

private Q_SLOTS:
    void selectedArticleChanged(const QString& title);

private:
    Ui::NewsDialog* ui;

    QHash<QString, NewsEntry> m_entries;
    bool m_article_list_hidden = false;
};
