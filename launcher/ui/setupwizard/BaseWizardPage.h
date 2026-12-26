#pragma once

#include <QWizardPage>
#include <QEvent>

class BaseWizardPage : public QWizardPage
{
    Q_OBJECT
public:
    explicit BaseWizardPage(QWidget* parent = nullptr) : QWizardPage(parent)
    {
    }
    virtual ~BaseWizardPage() {};

    virtual bool wantsRefreshButton()
    {
        return false;
    }
    virtual void refresh()
    {
    }

protected:
    virtual void retranslate() = 0;
    void changeEvent(QEvent* event) override
    {
        if (event->type() == QEvent::LanguageChange)
        {
            retranslate();
        }
        QWizardPage::changeEvent(event);
    }
};
