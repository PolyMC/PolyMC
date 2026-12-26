#pragma once

#include <QString>
#include <QVariant>

#include "ResourceFolderModel.h"
#include "ResourcePack.h"

class ResourcePackFolderModel : public ResourceFolderModel
{
    Q_OBJECT
public:
    enum Columns
    {
        ActiveColumn = 0,
        NameColumn,
        PackFormatColumn,
        DateColumn,
        SourceColumn,
        UpdateColumn,
        NUM_COLUMNS
    };

    explicit ResourcePackFolderModel(const QString& dir);

    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;

    [[nodiscard]] QVariant headerData(
        int section, Qt::Orientation orientation,
        int role = Qt::DisplayRole) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent) const override;

    [[nodiscard]] Task* createUpdateTask() override;
    [[nodiscard]] Task* createParseTask(Resource& resource,
                                        int ticket) override;

protected:
    void applyParseResult(Resource& resource, Task& task) override;
    [[nodiscard]] virtual QString packFormatToolTip() const;
};
