#include "ReviewMessageBox.h"
#include "ui_ReviewMessageBox.h"

#include <QPushButton>
#include <QDialogButtonBox>
#include <QTreeWidgetItem>

ReviewMessageBox::ReviewMessageBox(QWidget* parent, QString const& title,
                                   QString const& /*icon*/)
    : QDialog(parent), ui(new Ui::ReviewMessageBox)
{
    ui->setupUi(this);

    if (!title.isEmpty())
    {
        setWindowTitle(title);
    }

    auto back_button = ui->buttonBox->button(QDialogButtonBox::Cancel);
    back_button->setText(tr("Back"));

    connect(ui->buttonBox, &QDialogButtonBox::accepted, this,
            &ReviewMessageBox::accept);
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this,
            &ReviewMessageBox::reject);
}

ReviewMessageBox::~ReviewMessageBox()
{
    delete ui;
}

ReviewMessageBox* ReviewMessageBox::create(QWidget* parent, QString&& title,
                                           QString&& icon)
{
    return new ReviewMessageBox(parent, title, icon);
}

void ReviewMessageBox::appendMod(ModInformation&& info)
{
    auto itemTop = new QTreeWidgetItem(ui->modTreeWidget);
    itemTop->setCheckState(0, Qt::CheckState::Checked);
    itemTop->setText(0, info.name);

    auto filenameItem = new QTreeWidgetItem(itemTop);
    filenameItem->setText(0, tr("Filename: %1").arg(info.filename));

    itemTop->insertChildren(0, {filenameItem});

    if (!info.required_by.isEmpty())
    {
        auto requiredByItem = new QTreeWidgetItem(itemTop);
        requiredByItem->setText(0, tr("Required by: %1").arg(info.required_by));
    }

    ui->modTreeWidget->addTopLevelItem(itemTop);
}

QStringList ReviewMessageBox::deselectedMods()
{
    QStringList list;

    auto* item = ui->modTreeWidget->topLevelItem(0);

    for (int i = 1; item != nullptr; ++i)
    {
        if (item->checkState(0) == Qt::CheckState::Unchecked)
        {
            list.append(item->text(0));
        }

        item = ui->modTreeWidget->topLevelItem(i);
    }

    return list;
}

void ReviewMessageBox::setDescription(const QString& desc)
{
    ui->explainLabel->setText(desc);
}

void ReviewMessageBox::setCheckLabel(const QString& desc)
{
    ui->onlyCheckedLabel->setText(desc);
}

#include "moc_ReviewMessageBox.cpp"
