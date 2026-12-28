#pragma once

#include <QString>

#include "BaseWizardPage.h"

class QLabel;
class QRadioButton;

class PasteWizardPage final : public BaseWizardPage
{
    Q_OBJECT

public:
    explicit PasteWizardPage(QWidget* parent = nullptr);
    ~PasteWizardPage() override = default;

    void initializePage() override;
    bool validatePage() override;
    void retranslate() override;

private:
    QLabel* m_label = nullptr;
    QRadioButton* m_default_radio = nullptr;
    QRadioButton* m_previous_radio = nullptr;
    QString m_prev_paste_url;
};
