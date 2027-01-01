// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#pragma once

#include "Validator.h"
#include "Logging.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDebug>
#include <QLatin1StringView>
#include <QString>
#include <QStringView>

#include <memory>
#include <utility>

namespace Net
{
class ChecksumValidator : public Validator
{
public:
    explicit ChecksumValidator(QCryptographicHash::Algorithm algorithm)
        : m_algorithm(algorithm), m_checksum(algorithm), m_verify(false)
    {
    }

    ChecksumValidator(QCryptographicHash::Algorithm algorithm,
                      QByteArray expected)
        : m_algorithm(algorithm),
          m_checksum(algorithm),
          m_expected(std::move(expected)),
          m_verify(true)
    {
    }

    virtual ~ChecksumValidator() = default;

    [[nodiscard]] static Result<QCryptographicHash::Algorithm> parseAlgorithm(
        QStringView name)
    {
        if (name.compare(QLatin1StringView("sha512"), Qt::CaseInsensitive) == 0)
        {
            return QCryptographicHash::Sha512;
        }
        if (name.compare(QLatin1StringView("sha256"), Qt::CaseInsensitive) == 0)
        {
            return QCryptographicHash::Sha256;
        }
        if (name.compare(QLatin1StringView("sha1"), Qt::CaseInsensitive) == 0)
        {
            return QCryptographicHash::Sha1;
        }
        if (name.compare(QLatin1StringView("md5"), Qt::CaseInsensitive) == 0)
        {
            return QCryptographicHash::Md5;
        }
        return Unexpected(
            QStringLiteral("Unsupported checksum algorithm: %1")
                .arg(name.isEmpty() ? QStringLiteral("<empty>")
                                    : name.toString()));
    }

    [[nodiscard]] static Result<QByteArray> parseHex(
        QCryptographicHash::Algorithm algorithm, QStringView hex)
    {
        const int expected_bytes = QCryptographicHash::hashLength(algorithm);
        if (expected_bytes <= 0)
        {
            return Unexpected(
                QStringLiteral("Unsupported checksum algorithm."));
        }
        if (hex.size() != expected_bytes * 2)
        {
            return Unexpected(
                QStringLiteral("Invalid checksum length: expected %1 hex "
                               "characters, got %2.")
                    .arg(expected_bytes * 2)
                    .arg(hex.size()));
        }

        QByteArray out;
        out.reserve(expected_bytes);
        for (qsizetype i = 0; i < hex.size(); i += 2)
        {
            const int hi = hexDigitValue(hex.at(i).unicode());
            const int lo = hexDigitValue(hex.at(i + 1).unicode());
            if (hi < 0 || lo < 0)
            {
                return Unexpected(QStringLiteral(
                    "Invalid checksum: contains non-hexadecimal characters."));
            }
            out.append(static_cast<char>((hi << 4) | lo));
        }
        return out;
    }

    [[nodiscard]] static Result<std::unique_ptr<ChecksumValidator>> create(
        QCryptographicHash::Algorithm algorithm, QStringView hex)
    {
        PTRY_VAR(auto raw, parseHex(algorithm, hex));
        return std::make_unique<ChecksumValidator>(algorithm, std::move(raw));
    }

    [[nodiscard]] static Result<std::unique_ptr<ChecksumValidator>> create(
        QStringView algorithm_name, QStringView hex)
    {
        PTRY_VAR(const auto algo, parseAlgorithm(algorithm_name));
        return create(algo, hex);
    }

public:
    void init() override
    {
        m_checksum.reset();
    }

    void write(const QByteArray& data) override
    {
        m_checksum.addData(data);
    }

    void abort() override
    {
        m_checksum.reset();
    }

    Result<> validate() override
    {
        if (!m_verify)
        {
            return {};
        }
        const int expected_len = QCryptographicHash::hashLength(m_algorithm);
        if (expected_len <= 0 || m_expected.size() != expected_len)
        {
            qCWarning(lcNet) << "Invalid expected checksum length:"
                             << m_expected.size() << "expected" << expected_len;
            return Unexpected(QStringLiteral(
                "Invalid expected checksum: wrong digest length."));
        }
        const QByteArray actual = hash();
        if (m_expected != actual)
        {
            const QString reason =
                QStringLiteral("Checksum mismatch: expected %1, got %2")
                    .arg(QString::fromLatin1(m_expected.toHex()),
                         QString::fromLatin1(actual.toHex()));
            qCWarning(lcNet) << reason;
            return Unexpected(reason);
        }
        return {};
    }

    QByteArray hash()
    {
        return m_checksum.result();
    }

    void setExpected(QByteArray expected)
    {
        m_expected = std::move(expected);
        m_verify = true;
    }

private:
    static constexpr int hexDigitValue(char16_t ch) noexcept
    {
        if (ch >= u'0' && ch <= u'9')
        {
            return ch - u'0';
        }
        if (ch >= u'a' && ch <= u'f')
        {
            return 10 + (ch - u'a');
        }
        if (ch >= u'A' && ch <= u'F')
        {
            return 10 + (ch - u'A');
        }
        return -1;
    }

    QCryptographicHash::Algorithm m_algorithm;
    QCryptographicHash m_checksum;
    QByteArray m_expected;
    bool m_verify = false;
};
}  // namespace Net
