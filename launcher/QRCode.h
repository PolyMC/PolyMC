// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>

#include <stdint.h>
#include <vector>

#define QR_ECC_LOW 0
#define QR_ECC_MEDIUM 1
#define QR_ECC_QUARTILE 2
#define QR_ECC_HIGH 3

class QRCode
{
public:
    static QRCode encodeText(const QString& text, int level = QR_ECC_MEDIUM);
    static QRCode encodeBytes(const QByteArray& data,
                              int level = QR_ECC_MEDIUM);

    bool isValid() const noexcept
    {
        return m_size > 0;
    }

    int version() const noexcept
    {
        return m_version;
    }

    int size() const noexcept
    {
        return m_size;
    }

    bool module(int col, int row) const noexcept;

    QImage toImage(int scale = 6, int border = 4) const;

private:
    QRCode() = default;
    QRCode(int version, int size, std::vector<uint8_t> modules);

    int m_version = 0;
    int m_size = 0;
    std::vector<uint8_t> m_modules;
};
