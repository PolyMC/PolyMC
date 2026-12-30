#pragma once

#include <memory>
#include <QDialog>
#include <minecraft/auth/MinecraftAccount.h>

namespace Ui
{
class SkinUploadDialog;
}

class SkinUploadDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SkinUploadDialog(MinecraftAccountPtr account,
                              QWidget* parent = nullptr);
    ~SkinUploadDialog() override;

public Q_SLOTS:
    void onButtonBoxAccepted();

    void onSkinBrowseClicked();

protected:
    MinecraftAccountPtr m_acct;

private:
    std::unique_ptr<Ui::SkinUploadDialog> ui;
};
