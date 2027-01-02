#include "SetupWizard.h"

#include "BaseWizardPage.h"

#include <QEvent>
#include <BuildConfig.h>

SetupWizard::SetupWizard(QWidget* parent) : QWizard(parent)
{
    setObjectName(QStringLiteral("SetupWizard"));
    resize(615, 659);
    // make it ugly everywhere to avoid variability in theming
    setWizardStyle(QWizard::ClassicStyle);
    setOptions(QWizard::NoCancelButton | QWizard::IndependentPages |
               QWizard::HaveCustomButton1);

    retranslate();

    connect(this, &QWizard::currentIdChanged, this, &SetupWizard::pageChanged);
    connect(this, &QWizard::customButtonClicked, this,
            &SetupWizard::onCustomButtonClicked);
}

void SetupWizard::retranslate()
{
    setButtonText(QWizard::NextButton, tr("&Next >"));
    setButtonText(QWizard::BackButton, tr("< &Back"));
    setButtonText(QWizard::FinishButton, tr("&Finish"));
    setButtonText(QWizard::CustomButton1, tr("&Refresh"));
    setWindowTitle(tr("%1 Quick Setup").arg(QString::fromUtf8(BuildConfig.LAUNCHER_NAME)));
}

BaseWizardPage* SetupWizard::getBasePage(int id) const
{
    return qobject_cast<BaseWizardPage*>(page(id));
}

BaseWizardPage* SetupWizard::getCurrentBasePage() const
{
    return getBasePage(currentId());
}

void SetupWizard::pageChanged(int id)
{
    auto* base_page = getBasePage(id);
    if (!base_page)
    {
        return;
    }
    if (base_page->wantsRefreshButton())
    {
        setButtonLayout({QWizard::CustomButton1, QWizard::Stretch,
                         QWizard::BackButton, QWizard::NextButton,
                         QWizard::FinishButton});
    }
    else
    {
        setButtonLayout({QWizard::Stretch, QWizard::BackButton,
                         QWizard::NextButton, QWizard::FinishButton});
    }
}

void SetupWizard::onCustomButtonClicked(int which)
{
    if (which == QWizard::CustomButton1)
    {
        refreshCurrentPage();
    }
}

void SetupWizard::refreshCurrentPage()
{
    if (auto* base_page = getCurrentBasePage())
    {
        base_page->refresh();
    }
}

void SetupWizard::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::LanguageChange)
    {
        retranslate();
    }
    QWizard::changeEvent(event);
}

SetupWizard::~SetupWizard()
{
}

#include "moc_SetupWizard.cpp"
