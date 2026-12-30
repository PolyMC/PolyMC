#include "ReviewMessageBox.h"
#include "ui_ReviewMessageBox.h"

#include <QPushButton>
#include <QDialogButtonBox>
#include <QTreeWidgetItem>

ReviewMessageBox::ReviewMessageBox(QWidget* parent, const QString& title,
                                   const QString& /*icon*/)
    : QDialog(parent), ui(std::make_unique<Ui::ReviewMessageBox>())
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

ReviewMessageBox::~ReviewMessageBox() = default;

ReviewMessageBox* ReviewMessageBox::create(QWidget* parent, QString&& title,
                                           QString&& icon)
{
    return new ReviewMessageBox(parent, title, icon);
}

void ReviewMessageBox::appendMod(ModInformation&& info)
{
    auto* top_item = new QTreeWidgetItem(ui->modTreeWidget);
    top_item->setCheckState(0, Qt::CheckState::Checked);
    top_item->setText(0, info.name);

    auto* filename_item = new QTreeWidgetItem(top_item);
    filename_item->setText(0, tr("Filename: %1").arg(info.filename));

    if (!info.required_by.isEmpty())
    {
        auto* required_by_item = new QTreeWidgetItem(top_item);
        required_by_item->setText(
            0, tr("Required by: %1").arg(info.required_by));
    }
}

QStringList ReviewMessageBox::deselectedMods() const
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

void ReviewMessageBox::setDescription(const QString& description)
{
    ui->explainLabel->setText(description);
}

void ReviewMessageBox::setCheckLabel(const QString& label)
{
    ui->onlyCheckedLabel->setText(label);
}

#include "moc_ReviewMessageBox.cpp"
