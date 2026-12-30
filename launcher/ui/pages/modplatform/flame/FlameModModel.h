#pragma once

#include "FlameModPage.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "modplatform/ModIndex.h"
#include "net/NetJob.h"
#include "ui/pages/modplatform/ModModel.h"

namespace FlameMod
{

class ListModel : public ModPlatform::ListModel
{
    Q_OBJECT

public:
    ListModel(FlameModPage* parent) : ModPlatform::ListModel(parent)
    {
    }
    ~ListModel() override = default;

private:
    NetJob::Ptr createInfoJob(
        const ModPlatform::IndexedPack& current) const override;
    [[nodiscard]] Result<> loadIndexedPack(ModPlatform::IndexedPack& m,
                                           QJsonObject& obj) noexcept override;
    [[nodiscard]] Result<> loadExtraPackInfo(
        ModPlatform::IndexedPack& m, QJsonObject& obj) noexcept override;
    [[nodiscard]] Result<> loadIndexedPackVersions(
        ModPlatform::IndexedPack& m, QJsonArray& arr) noexcept override;

    QJsonArray documentToArray(QJsonDocument& obj) const override;

    static constexpr std::array<QLatin1StringView, 6> k_sorts = {
        QLatin1StringView("Featured"),
        QLatin1StringView("Popularity"),
        QLatin1StringView("LastUpdated"),
        QLatin1StringView("Name"),
        QLatin1StringView("Author"),
        QLatin1StringView("TotalDownloads"),
    };
    std::span<const QLatin1StringView> getSorts() const override
    {
        return k_sorts;
    }
};

}  // namespace FlameMod
