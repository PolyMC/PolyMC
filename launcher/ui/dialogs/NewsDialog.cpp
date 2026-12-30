#include "NewsDialog.h"
#include "ui_NewsDialog.h"

#include <QListWidget>
#include <QPushButton>

using namespace Qt::StringLiterals;

NewsDialog::NewsDialog(const QList<NewsEntry>& entries, QWidget* parent)
    : QDialog(parent), ui(std::make_unique<Ui::NewsDialog>()), m_entries(entries)
{
    ui->setupUi(this);

    for (const auto& entry : m_entries)
    {
        ui->articleListWidget->addItem(entry.title);
    }

    connect(ui->articleListWidget, &QListWidget::currentRowChanged, this,
            &NewsDialog::selectedArticleChanged);
    connect(ui->toggleListButton, &QPushButton::clicked, this,
            &NewsDialog::toggleArticleList);

    m_article_list_hidden = ui->articleListWidget->isHidden();

    // The news may not have loaded (yet), for example when offline
    if (m_entries.isEmpty())
    {
        ui->articleTitleLabel->clear();
        return;
    }
    ui->articleListWidget->setCurrentRow(0);
}

NewsDialog::~NewsDialog() = default;

void NewsDialog::selectedArticleChanged(int row)
{
    if (row < 0 || row >= m_entries.size())
    {
        return;
    }
    const auto& article_entry = m_entries.at(row);

    ui->articleTitleLabel->setText(
        u"<a href=\"%1\">%2</a>"_s
            .arg(article_entry.link.toHtmlEscaped(),
                 article_entry.title.toHtmlEscaped()));
    ui->currentArticleContentBrowser->setText(article_entry.content);
}

void NewsDialog::toggleArticleList()
{
    m_article_list_hidden = !m_article_list_hidden;

    ui->articleListWidget->setHidden(m_article_list_hidden);

    if (m_article_list_hidden)
    {
        ui->toggleListButton->setText(tr("Show article list"));
    }
    else
    {
        ui->toggleListButton->setText(tr("Hide article list"));
    }
}

#include "moc_NewsDialog.cpp"
