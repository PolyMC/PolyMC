#pragma once

#include <memory>
#include <QDialog>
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
    void selectedArticleChanged(int row);

private:
    std::unique_ptr<Ui::NewsDialog> ui;

    QList<NewsEntry> m_entries;
    bool m_article_list_hidden = false;
};
