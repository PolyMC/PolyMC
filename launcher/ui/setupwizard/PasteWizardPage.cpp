#include "PasteWizardPage.h"
#include "ui_PasteWizardPage.h"

#include "Application.h"
#include "net/PasteUpload.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

PasteWizardPage::PasteWizardPage(QWidget* parent)
    : BaseWizardPage(parent), ui(new Ui::PasteWizardPage)
{
    ui->setupUi(this);
    m_prevPasteURL = APPLICATION->settings()->get(u"PastebinURL"_s).toString();
}

PasteWizardPage::~PasteWizardPage()
{
    delete ui;
}

void PasteWizardPage::initializePage()
{
}

bool PasteWizardPage::validatePage()
{
    const auto settings = APPLICATION->settings();
    settings->reset(u"PastebinURL"_s);
    if (ui->previousSettingsRadioButton->isChecked())
    {
        const bool using_default_base =
            m_prevPasteURL ==
            PasteUpload::PasteTypes.at(PasteUpload::PasteType::NullPointer)
                .defaultBase;
        settings->set(u"PastebinType"_s, PasteUpload::PasteType::NullPointer);
        if (!using_default_base)
        {
            settings->set(u"PastebinCustomAPIBase"_s, m_prevPasteURL);
        }
    }

    return true;
}

void PasteWizardPage::retranslate()
{
    ui->retranslateUi(this);
}

#include "moc_PasteWizardPage.cpp"
