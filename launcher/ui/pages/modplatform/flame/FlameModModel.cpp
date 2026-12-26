#include "FlameModModel.h"
#include "Application.h"
#include "Json.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/flame/FlameModIndex.h"

namespace FlameMod
{

// NOLINTNEXTLINE(modernize-avoid-c-arrays)
const char* ListModel::sorts[6]{"Featured", "Popularity", "LastUpdated",
                                "Name",     "Author",     "TotalDownloads"};

Result<> ListModel::loadIndexedPack(ModPlatform::IndexedPack& m,
                                    QJsonObject& obj) noexcept
{
    return FlameMod::loadIndexedPack(m, obj);
}

NetJob::Ptr ListModel::createInfoJob(const ModPlatform::IndexedPack& current,
                                     QByteArray* response) const
{
    auto* api = static_cast<const FlameAPI*>(m_parent->apiProvider());
    return api->getModDescription(current.addonId.toString(), response);
}

// We already deal with the URLs when initializing the pack, due to the API
// response's structure
Result<> ListModel::loadExtraPackInfo(ModPlatform::IndexedPack& m,
                                      QJsonObject& obj) noexcept
{
    FlameMod::loadBody(m, obj);
    return {};
}

Result<> ListModel::loadIndexedPackVersions(ModPlatform::IndexedPack& m,
                                            QJsonArray& arr) noexcept
{
    return FlameMod::loadIndexedPackVersions(m, arr, m_parent->m_instance);
}

QJsonArray ListModel::documentToArray(QJsonDocument& obj) const
{
    return Json::ensureArray(obj.object(), "data");
}

}  // namespace FlameMod

#include "moc_FlameModModel.cpp"
