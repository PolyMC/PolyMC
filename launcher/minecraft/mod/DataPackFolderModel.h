#pragma once

#include <QString>
#include <QVariant>

#include "DataPack.h"
#include "ResourcePackFolderModel.h"

class DataPackFolderModel : public ResourcePackFolderModel
{
    Q_OBJECT
public:
    explicit DataPackFolderModel(const QString& dir);

    [[nodiscard]] QVariant headerData(
        int section, Qt::Orientation orientation,
        int role = Qt::DisplayRole) const override;

    [[nodiscard]] Task* createUpdateTask() override;

protected:
    [[nodiscard]] QString packFormatToolTip() const override;
};
