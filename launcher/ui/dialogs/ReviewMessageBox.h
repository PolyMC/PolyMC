#pragma once

#include <memory>
#include <QDialog>
#include <QString>
#include <QStringList>

namespace Ui
{
class ReviewMessageBox;
}

class ReviewMessageBox : public QDialog
{
    Q_OBJECT

public:
    static ReviewMessageBox* create(QWidget* parent, QString&& title,
                                    QString&& icon = QStringLiteral(""));

    using ModInformation = struct
    {
        QString name;
        QString filename;
        // Set for dependencies, the mod that needs it
        QString required_by;
    };

    void appendMod(ModInformation&& info);
    QStringList deselectedMods() const;

    void setDescription(const QString& description);
    void setCheckLabel(const QString& label);

    ~ReviewMessageBox();

protected:
    ReviewMessageBox(QWidget* parent, const QString& title,
                     const QString& icon);

    std::unique_ptr<Ui::ReviewMessageBox> ui;
};
