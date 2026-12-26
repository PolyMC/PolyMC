#pragma once
#include <QByteArray>

class GZip
{
public:
    static bool unzip(const QByteArray& compressed,
                      QByteArray& uncompressed) noexcept;
    static bool zip(const QByteArray& uncompressed,
                    QByteArray& compressed) noexcept;
};
