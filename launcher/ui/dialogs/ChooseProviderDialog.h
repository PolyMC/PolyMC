#pragma once

#include <memory>
#include <QButtonGroup>
#include <QDialog>
#include <QList>
#include <QString>

#include "modplatform/ModIndex.h"
#include "modplatform/modrinth/ModrinthSource.h"

namespace Ui
{
class ChooseProviderDialog;
}

class ChooseProviderDialog : public QDialog
{
    Q_OBJECT

    struct Response
    {
        bool m_cancelled = true;
        bool skip_all = false;
        bool confirm_all = false;

        bool try_others = false;

        ModPlatform::Provider chosen = ModPlatform::Provider::MODRINTH;
        // Only used with Modrinth
        Modrinth::Source source;
    };

    struct Choice
    {
        ModPlatform::Provider provider;
        Modrinth::Source source;
    };

public:
    explicit ChooseProviderDialog(QWidget* parent, bool single = false,
                                  bool skippable = true);
    ~ChooseProviderDialog();

    Response getResponse() const
    {
        return m_response;
    }

    void setDescription(const QString& description);

private Q_SLOTS:
    void skipOne();
    void skipAll();
    void confirmOne();
    void confirmAll();

private:
    void addProviders();

    Choice getSelectedChoice() const;

private:
    std::unique_ptr<Ui::ChooseProviderDialog> ui;

    QButtonGroup m_providers;
    // Indexed by the IDs of the buttons in m_providers
    QList<Choice> m_choices;

    Response m_response;
};
