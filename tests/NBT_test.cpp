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

#include <QTest>

#include "NBT.h"

using namespace Qt::StringLiterals;

class NBTTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void modifiedUtf8EmojiAndNulRoundTrip()
    {
        const QString emoji = u"Hi \U0001F600!"_s;
        const QByteArray expected_emoji_bytes(
            "Hi \xED\xA0\xBD\xED\xB8\x80!", 10);

        const NBT::Tag emoji_tag = NBT::Tag::makeString(emoji);
        QCOMPARE(emoji_tag.asBytes(), expected_emoji_bytes);
        QCOMPARE(emoji_tag.asString(), emoji);

        // Java-written Modified UTF-8 bytes decode back to the exact emoji.
        const NBT::Tag java_emoji = NBT::Tag::makeString(expected_emoji_bytes);
        QCOMPARE(java_emoji.asString(), emoji);

        const QString with_nul = u"a"_s + QChar(0) + u"b"_s;
        const QByteArray expected_nul_bytes("a\xC0\x80" "b", 4);

        const NBT::Tag nul_tag = NBT::Tag::makeString(with_nul);
        QCOMPARE(nul_tag.asBytes(), expected_nul_bytes);
        QCOMPARE(nul_tag.asString(), with_nul);

        const NBT::Tag java_nul = NBT::Tag::makeString(expected_nul_bytes);
        QCOMPARE(java_nul.asString(), with_nul);

        // BMP 1-, 2-, and 3-byte code points match standard UTF-8.
        const QString bmp = u"\u00A76Gold \u00E9 \u20AC \u4E2D"_s;
        const NBT::Tag bmp_tag = NBT::Tag::makeString(bmp);
        QCOMPARE(bmp_tag.asBytes(), bmp.toUtf8());
        QCOMPARE(bmp_tag.asString(), bmp);

        // Serialize and parse round-trip preserves exact bytes and strings.
        NBT::Compound root;
        root.set("emoji", NBT::Tag::makeString(emoji));
        root.set("nul", NBT::Tag::makeString(with_nul));
        const auto serialized = NBT::serialize(root);
        QVERIFY(bool(serialized));
        const auto parsed = NBT::parse(serialized.value());
        QVERIFY(bool(parsed));
        const auto* parsed_emoji =
            parsed.value().m_compound.find("emoji", NBT::TagType::String);
        QVERIFY(parsed_emoji != nullptr);
        QCOMPARE(parsed_emoji->asBytes(), expected_emoji_bytes);
        QCOMPARE(parsed_emoji->asString(), emoji);
        const auto* parsed_nul =
            parsed.value().m_compound.find("nul", NBT::TagType::String);
        QVERIFY(parsed_nul != nullptr);
        QCOMPARE(parsed_nul->asBytes(), expected_nul_bytes);
        QCOMPARE(parsed_nul->asString(), with_nul);
    }

    void decodeFallbackStandardUtf8AndMalformed()
    {
        // Legacy 4-byte UTF-8 emoji written by older tools still decodes.
        const QByteArray std_utf8_emoji("\xF0\x9F\x98\x80", 4);
        QCOMPARE(NBT::Tag::makeString(std_utf8_emoji).asString(),
                 u"\U0001F600"_s);

        // Truncated/invalid sequences decode safely to replacement characters.
        const QByteArray truncated("\xED\xA0", 2);
        QCOMPARE(NBT::Tag::makeString(truncated).asString(),
                 QString(2, QChar::ReplacementCharacter));
    }
};

QTEST_GUILESS_MAIN(NBTTest)

#include "NBT_test.moc"
