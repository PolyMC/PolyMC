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
    auto s = APPLICATION->settings();
    s->reset(u"PastebinURL"_s);
    if (ui->previousSettingsRadioButton->isChecked())
    {
        bool usingDefaultBase =
            m_prevPasteURL ==
            PasteUpload::PasteTypes.at(PasteUpload::PasteType::NullPointer)
                .defaultBase;
        s->set(u"PastebinType"_s, PasteUpload::PasteType::NullPointer);
        if (!usingDefaultBase)
        {
            s->set(u"PastebinCustomAPIBase"_s, m_prevPasteURL);
        }
    }

    return true;
}

void PasteWizardPage::retranslate()
{
    ui->retranslateUi(this);
}

#include "moc_PasteWizardPage.cpp"
