#pragma once
#include <QByteArray>
#include <QByteArrayView>

class GZip
{
public:
    static bool unzip(QByteArrayView compressed,
                      QByteArray& uncompressed) noexcept;
    static bool zip(QByteArrayView uncompressed,
                    QByteArray& compressed) noexcept;
};
