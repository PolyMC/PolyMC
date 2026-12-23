#include "PasteWizardPage.h"
#include "ui_PasteWizardPage.h"

#include "Application.h"
#include "net/PasteUpload.h"
#include "settings/SettingsObject.h"

PasteWizardPage::PasteWizardPage(QWidget* parent)
    : BaseWizardPage(parent), ui(new Ui::PasteWizardPage)
{
    ui->setupUi(this);
    m_prevPasteURL = APPLICATION->settings()->get("PastebinURL").toString();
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
    auto s = APPLICATION->settings();
    s->reset("PastebinURL");
    if (ui->previousSettingsRadioButton->isChecked())
    {
        bool usingDefaultBase =
            m_prevPasteURL ==
            PasteUpload::PasteTypes.at(PasteUpload::PasteType::NullPointer)
                .defaultBase;
        s->set("PastebinType", PasteUpload::PasteType::NullPointer);
        if (!usingDefaultBase)
        {
            s->set("PastebinCustomAPIBase", m_prevPasteURL);
        }
    }

    return true;
}

void PasteWizardPage::retranslate()
{
    ui->retranslateUi(this);
}

#include "moc_PasteWizardPage.cpp"
