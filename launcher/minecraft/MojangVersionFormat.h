#pragma once

#include <ProblemProvider.h>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <Result.h>
#include <minecraft/Library.h>
#include <minecraft/VersionFile.h>

class MojangVersionFormat
{
    friend class OneSixVersionFormat;

protected:
    // does not include libraries
    [[nodiscard]] static Result<> readVersionProperties(const QJsonObject& in,
                                                        VersionFile* out);
    // does not include libraries
    static void writeVersionProperties(const VersionFile* in, QJsonObject& out);

public:
    // version files / profile patches
    [[nodiscard]] static Result<VersionFilePtr> versionFileFromJson(
        const QJsonDocument& doc, const QString& filename);
    static QJsonDocument versionFileToJson(const VersionFilePtr& patch);

    // libraries
    [[nodiscard]] static Result<LibraryPtr> libraryFromJson(
        ProblemContainer& problems, const QJsonObject& object,
        const QString& filename);
    static QJsonObject libraryToJson(Library* library);
};
