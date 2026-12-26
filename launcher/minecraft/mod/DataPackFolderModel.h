#pragma once

#include <QString>
#include <QVariant>

#include "ResourceFolderModel.h"

#include "DataPack.h"

class DataPackFolderModel : public ResourceFolderModel
{
    Q_OBJECT
public:
    enum Columns
    {
        ActiveColumn = 0,
        NameColumn,
        PackFormatColumn,
        DateColumn,
        NUM_COLUMNS
    };

    explicit DataPackFolderModel(const QString& dir);

    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;

    [[nodiscard]] QVariant headerData(
        int section, Qt::Orientation orientation,
        int role = Qt::DisplayRole) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent) const override;

    [[nodiscard]] Task* createUpdateTask() override;
    [[nodiscard]] Task* createParseTask(Resource& resource) override;

    RESOURCE_HELPERS(DataPack)

private Q_SLOTS:
    void onParseSucceeded(int ticket, QString id) override;
};
