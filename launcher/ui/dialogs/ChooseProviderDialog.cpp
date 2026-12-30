#include "ChooseProviderDialog.h"
#include "Application.h"
#include "ui_ChooseProviderDialog.h"

#include <QPushButton>
#include <QRadioButton>

ChooseProviderDialog::ChooseProviderDialog(QWidget* parent, bool single,
                                           bool skippable)
    : QDialog(parent), ui(std::make_unique<Ui::ChooseProviderDialog>())
{
    ui->setupUi(this);

    addProviders();
    m_providers.button(0)->click();

    connect(ui->skipOneButton, &QPushButton::clicked, this,
            &ChooseProviderDialog::skipOne);
    connect(ui->skipAllButton, &QPushButton::clicked, this,
            &ChooseProviderDialog::skipAll);

    connect(ui->confirmOneButton, &QPushButton::clicked, this,
            &ChooseProviderDialog::confirmOne);
    connect(ui->confirmAllButton, &QPushButton::clicked, this,
            &ChooseProviderDialog::confirmAll);

    if (single)
    {
        ui->skipAllButton->hide();
        ui->skipAllButton->setEnabled(false);
        ui->confirmAllButton->hide();
        ui->confirmAllButton->setEnabled(false);
    }

    if (!skippable)
    {
        ui->skipOneButton->hide();
        ui->skipOneButton->setEnabled(false);
        ui->skipAllButton->hide();
        ui->skipAllButton->setEnabled(false);
    }
}

ChooseProviderDialog::~ChooseProviderDialog() = default;

void ChooseProviderDialog::setDescription(const QString& description)
{
    ui->explanationLabel->setText(description);
}

void ChooseProviderDialog::skipOne()
{
    m_response.m_cancelled = false;
    reject();
}
void ChooseProviderDialog::skipAll()
{
    m_response.m_cancelled = false;
    m_response.skip_all = true;
    reject();
}

void ChooseProviderDialog::confirmOne()
{
    const auto choice = getSelectedChoice();
    m_response.m_cancelled = false;
    m_response.chosen = choice.provider;
    m_response.source = choice.source;
    m_response.try_others = ui->tryOthersCheckbox->isChecked();
    accept();
}
void ChooseProviderDialog::confirmAll()
{
    const auto choice = getSelectedChoice();
    m_response.m_cancelled = false;
    m_response.chosen = choice.provider;
    m_response.source = choice.source;
    m_response.confirm_all = true;
    m_response.try_others = ui->tryOthersCheckbox->isChecked();
    accept();
}

ChooseProviderDialog::Choice ChooseProviderDialog::getSelectedChoice() const
{
    return m_choices.value(m_providers.checkedId(),
                           {ModPlatform::Provider::MODRINTH, {}});
}

void ChooseProviderDialog::addProviders()
{
    m_choices.append({ModPlatform::Provider::MODRINTH, {}});
    if (APPLICATION->capabilities() & Application::SupportsFlame)
    {
        m_choices.append({ModPlatform::Provider::FLAME, {}});
    }
    for (const auto& source : Modrinth::customSources())
    {
        m_choices.append({ModPlatform::Provider::MODRINTH, source});
    }

    for (int i = 0; i < m_choices.size(); i++)
    {
        const auto& choice = m_choices.at(i);
        const QString name =
            choice.source.isOfficial()
                ? ModPlatform::ProviderCapabilities::readableName(
                      choice.provider)
                : choice.source.displayName();

        auto* button = new QRadioButton(name, this);
        m_providers.addButton(button, i);
        ui->providersLayout->addWidget(button);
    }
}

#include "moc_ChooseProviderDialog.cpp"
