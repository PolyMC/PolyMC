#include "NewsDialog.h"
#include "ui_NewsDialog.h"

#include <QListWidget>
#include <QPushButton>

using namespace Qt::StringLiterals;

NewsDialog::NewsDialog(const QList<NewsEntry>& entries, QWidget* parent)
    : QDialog(parent), ui(new Ui::NewsDialog())
{
    ui->setupUi(this);

    for (const auto& entry : entries)
    {
        ui->articleListWidget->addItem(entry.title);
        m_entries.insert(entry.title, entry);
    }

    connect(ui->articleListWidget, &QListWidget::currentTextChanged, this,
            &NewsDialog::selectedArticleChanged);
    connect(ui->toggleListButton, &QPushButton::clicked, this,
            &NewsDialog::toggleArticleList);

    m_article_list_hidden = ui->articleListWidget->isHidden();

    // The news may not have loaded (yet), for example when offline
    auto* first_item = ui->articleListWidget->item(0);
    if (!first_item)
    {
        ui->articleTitleLabel->clear();
        return;
    }
    first_item->setSelected(true);

    const auto article_entry_it = m_entries.constFind(first_item->text());
    if (article_entry_it == m_entries.constEnd())
    {
        ui->articleTitleLabel->clear();
        return;
    }
    const auto& article_entry = article_entry_it.value();
    ui->articleTitleLabel->setText(
        u"<a href=\"%1\">%2</a>"_s
            .arg(article_entry.link.toHtmlEscaped(),
                 first_item->text().toHtmlEscaped()));
    ui->currentArticleContentBrowser->setText(article_entry.content);
}

NewsDialog::~NewsDialog()
{
    delete ui;
}

void NewsDialog::selectedArticleChanged(const QString& title)
{
    const auto article_entry_it = m_entries.constFind(title);
    if (article_entry_it == m_entries.constEnd())
    {
        return;
    }
    const auto& article_entry = article_entry_it.value();

    ui->articleTitleLabel->setText(
        u"<a href=\"%1\">%2</a>"_s
            .arg(article_entry.link.toHtmlEscaped(),
                 title.toHtmlEscaped()));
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
