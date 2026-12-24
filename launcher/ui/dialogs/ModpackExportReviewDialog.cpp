// SPDX-License-Identifier: GPL-3.0-only

#include "ModpackExportReviewDialog.h"

#include "DesktopServices.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
constexpr int PageRole = Qt::UserRole;

struct GroupTotals
{
    qsizetype count = 0;
    qint64 size = 0;
};

GroupTotals addGroup(QTreeWidget* tree, const QString& title,
                     const QList<ModpackExport::ReviewEntry>& entries,
                     ModpackExport::ReviewEntry::Source source)
{
    const QLocale locale;
    QList<QTreeWidgetItem*> items;
    qint64 size = 0;
    for (const auto& entry : entries)
    {
        if (entry.source != source)
        {
            continue;
        }
        auto* item = new QTreeWidgetItem(
            {entry.disabled ? ModpackExportReviewDialog::tr("%1 (disabled)").arg(entry.path)
                            : entry.path,
             entry.title, locale.formattedDataSize(entry.size)});
        item->setToolTip(0, entry.path);
        item->setToolTip(1, entry.pageUrl);
        item->setData(0, PageRole, entry.pageUrl);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        items.append(item);
        size += entry.size;
    }

    if (items.isEmpty())
    {
        return {};
    }

    auto* group = new QTreeWidgetItem(
        tree, {u"%1 (%2)"_s.arg(title).arg(items.size()), QString(),
               locale.formattedDataSize(size)});
    group->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
    auto font = group->font(0);
    font.setBold(true);
    group->setFont(0, font);
    group->addChildren(items);
    group->sortChildren(0, Qt::AscendingOrder);
    group->setExpanded(true);
    return {items.size(), size};
}

void openPage(QTreeWidgetItem* item)
{
    const QUrl url(item->data(0, PageRole).toString());
    if (!url.isEmpty())
    {
        DesktopServices::openUrl(url);
    }
}
}  // namespace

ModpackExportReviewDialog::ModpackExportReviewDialog(
    const QString& platform, const QList<ModpackExport::ReviewEntry>& entries,
    QWidget* parent)
    : QDialog(parent)
{
    using Source = ModpackExport::ReviewEntry::Source;

    setWindowTitle(tr("Review modpack"));
    resize(720, 500);

    auto* layout = new QVBoxLayout(this);
    auto* summary = new QLabel(this);
    summary->setWordWrap(true);
    layout->addWidget(summary);

    auto* tree = new QTreeWidget(this);
    tree->setObjectName(u"filesTree"_s);
    tree->setHeaderLabels({tr("File"), tr("Found as"), tr("Size")});
    tree->setAlternatingRowColors(true);
    tree->setUniformRowHeights(true);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    tree->header()->resizeSection(1, 220);
    tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    layout->addWidget(tree);

    const QLocale locale;
    const auto found = addGroup(tree, tr("Found on %1").arg(platform), entries,
                                Source::Platform);
    const auto recorded = addGroup(tree, tr("Linked to original download"),
                                   entries, Source::Recorded);
    const auto bundled =
        addGroup(tree, tr("Not found, bundled"), entries, Source::Bundled);
    const auto linked_count = found.count + recorded.count;

    auto text = tr("%1 of %2 mods and packs will be linked to.")
                    .arg(linked_count)
                    .arg(entries.size());
    if (linked_count != entries.size())
    {
        text += u' ' + tr("The others add %1 (before compression) to the "
                         "modpack. Make sure you are allowed to share them "
                         "before you publish it.")
                          .arg(locale.formattedDataSize(bundled.size));
    }
    if (std::ranges::any_of(entries, &ModpackExport::ReviewEntry::disabled))
    {
        text += u' ' + tr("Disabled files are optional if they are linked to, "
                         "and stay disabled if they are bundled.");
    }
    summary->setText(text);

    connect(tree, &QTreeWidget::itemDoubleClicked, this,
            &openPage);

    auto* hint = new QLabel(tr("Double-click a found file to open its page."));
    hint->setVisible(linked_count > 0);
    layout->addWidget(hint);

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Export"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Go back"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

#include "moc_ModpackExportReviewDialog.cpp"
