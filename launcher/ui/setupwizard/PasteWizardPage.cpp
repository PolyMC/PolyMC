#include "PasteWizardPage.h"

#include <QButtonGroup>
#include <QFrame>
#include <QLabel>
#include <QRadioButton>
#include <QVBoxLayout>

#include "Application.h"
#include "net/PasteUpload.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

PasteWizardPage::PasteWizardPage(QWidget* parent) : BaseWizardPage(parent)
{
    auto* layout = new QVBoxLayout(this);

    m_label = new QLabel(this);
    m_label->setWordWrap(true);
    layout->addWidget(m_label);

    auto* line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    layout->addWidget(line);

    auto* group = new QButtonGroup(this);
    m_default_radio = new QRadioButton(this);
    m_default_radio->setChecked(true);
    group->addButton(m_default_radio);
    layout->addWidget(m_default_radio);

    m_previous_radio = new QRadioButton(this);
    group->addButton(m_previous_radio);
    layout->addWidget(m_previous_radio);

    layout->addStretch(1);

    retranslate();
    m_prev_paste_url =
        APPLICATION->settings()->get(u"PastebinURL"_s).toString();
}

void PasteWizardPage::initializePage()
{
}

bool PasteWizardPage::validatePage()
{
    const auto settings = APPLICATION->settings();
    settings->reset(u"PastebinURL"_s);
    if (m_previous_radio->isChecked())
    {
        const bool using_default_base =
            m_prev_paste_url ==
            PasteUpload::PasteTypes.at(PasteUpload::PasteType::NullPointer)
                .defaultBase;
        settings->set(u"PastebinType"_s, PasteUpload::PasteType::NullPointer);
        if (!using_default_base)
        {
            settings->set(u"PastebinCustomAPIBase"_s, m_prev_paste_url);
        }
    }

    return true;
}

void PasteWizardPage::retranslate()
{
    m_label->setText(
        tr("The default paste service has changed to mclo.gs, please choose "
           "what you want to do with your settings."));
    m_default_radio->setText(tr("Use new default service"));
    m_previous_radio->setText(tr("Keep previous settings"));
}

#include "moc_PasteWizardPage.cpp"
