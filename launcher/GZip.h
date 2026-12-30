#pragma once
#include <pmc/Result.h>
#include <QByteArray>
#include <QByteArrayView>

class GZip
{
public:
    enum class UnzipError
    {
        InvalidLimit,
        InitFailed,
        CorruptData,
        LimitExceeded,
    };

    [[nodiscard]] static Result<QByteArray, UnzipError> unzip(
        QByteArrayView compressed, qsizetype limit = 0) noexcept;
    [[nodiscard]] static Result<QByteArray> zip(
        QByteArrayView uncompressed) noexcept;
};
