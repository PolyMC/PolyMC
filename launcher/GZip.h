#pragma once
#include <QByteArray>
#include <QByteArrayView>

class GZip
{
public:
    static bool unzip(QByteArrayView compressed, QByteArray& uncompressed,
                      qsizetype limit = 0, bool* exceeded = nullptr) noexcept;
    static bool zip(QByteArrayView uncompressed,
                    QByteArray& compressed) noexcept;
};
