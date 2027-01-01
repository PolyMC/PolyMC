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

#include "minecraft/launch/MinecraftServerTarget.h"

using namespace Qt::StringLiterals;

class MinecraftServerTargetTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_parseStrictValid_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected_address");
        QTest::addColumn<quint16>("expected_port");

        QTest::newRow("hostname")
            << u"play.example.com"_s << u"play.example.com"_s
            << quint16{25565};
        QTest::newRow("hostname with port")
            << u"play.example.com:25566"_s << u"play.example.com"_s
            << quint16{25566};
        QTest::newRow("localhost")
            << u"localhost"_s << u"localhost"_s << quint16{25565};
        QTest::newRow("min port")
            << u"localhost:1"_s << u"localhost"_s << quint16{1};
        QTest::newRow("max port")
            << u"my-server-1.local:65535"_s << u"my-server-1.local"_s
            << quint16{65535};
        QTest::newRow("fqdn trailing dot")
            << u"play.example.com."_s << u"play.example.com."_s
            << quint16{25565};
        QTest::newRow("alphanumeric single label")
            << u"mc1"_s << u"mc1"_s << quint16{25565};
        QTest::newRow("hostname with underscore")
            << u"my_server.example.com"_s << u"my_server.example.com"_s
            << quint16{25565};
        QTest::newRow("hostname with leading underscore")
            << u"_mc.example.com:25566"_s << u"_mc.example.com"_s
            << quint16{25566};
        QTest::newRow("idn hostname preserves unicode")
            << u"m\u00fcnchen.de"_s << u"m\u00fcnchen.de"_s << quint16{25565};
        QTest::newRow("idn hostname with port preserves unicode")
            << u"m\u00fcnchen.de:25566"_s << u"m\u00fcnchen.de"_s
            << quint16{25566};
        QTest::newRow("leading and trailing whitespace trimmed")
            << u"  play.example.com:25565  "_s << u"play.example.com"_s
            << quint16{25565};
        QTest::newRow("trailing space on localhost trimmed")
            << u"localhost "_s << u"localhost"_s << quint16{25565};
        QTest::newRow("ipv4")
            << u"127.0.0.1"_s << u"127.0.0.1"_s << quint16{25565};
        QTest::newRow("ipv4 with port")
            << u"192.0.2.42:19132"_s << u"192.0.2.42"_s << quint16{19132};
        QTest::newRow("ipv4 zeroes")
            << u"0.0.0.0:1"_s << u"0.0.0.0"_s << quint16{1};
        QTest::newRow("ipv6 loopback")
            << u"[::1]"_s << u"::1"_s << quint16{25565};
        QTest::newRow("ipv6 loopback with port")
            << u"[::1]:25565"_s << u"::1"_s << quint16{25565};
        QTest::newRow("ipv6 full with port")
            << u"[2001:db8::1]:19132"_s << u"2001:db8::1"_s << quint16{19132};
        QTest::newRow("ipv6 ipv4-mapped")
            << u"[::ffff:192.0.2.1]:25565"_s << u"::ffff:192.0.2.1"_s
            << quint16{25565};
        QTest::newRow("ipv6 link-local with zone")
            << u"[fe80::1%eth0]:25565"_s << u"fe80::1%eth0"_s
            << quint16{25565};
    }

    void test_parseStrictValid()
    {
        QFETCH(QString, input);
        QFETCH(QString, expected_address);
        QFETCH(quint16, expected_port);

        const auto res = MinecraftServerTarget::parseStrict(input);
        QVERIFY2(res, res ? "" : qPrintable(res.error()));
        QCOMPARE(res.value().address, expected_address);
        QCOMPARE(res.value().port, expected_port);
    }

    void test_parseStrictInvalid_data()
    {
        QTest::addColumn<QString>("input");

        QTest::newRow("empty") << u""_s;
        QTest::newRow("spaces only") << u"   "_s;
        QTest::newRow("internal space") << u"play example.com"_s;
        QTest::newRow("newline") << u"play.example.com\nfoo"_s;
        QTest::newRow("c1 control") << u"play.example.com\u009b31m"_s;
        QTest::newRow("line separator") << u"play.example.com\u2028foo"_s;
        QTest::newRow("empty host with port") << u":25565"_s;
        QTest::newRow("empty port") << u"example.com:"_s;
        QTest::newRow("port zero") << u"example.com:0"_s;
        QTest::newRow("port too large") << u"example.com:65536"_s;
        QTest::newRow("port huge") << u"example.com:999999"_s;
        QTest::newRow("port negative") << u"example.com:-1"_s;
        QTest::newRow("port plus sign") << u"example.com:+25565"_s;
        QTest::newRow("port leading zero") << u"example.com:025565"_s;
        QTest::newRow("port non-numeric") << u"example.com:abc"_s;
        QTest::newRow("extra colon") << u"example.com:25565:1"_s;
        QTest::newRow("unbracketed ipv6 loopback") << u"::1"_s;
        QTest::newRow("unbracketed ipv6") << u"2001:db8::1"_s;
        QTest::newRow("unclosed bracket") << u"[::1"_s;
        QTest::newRow("stray closing bracket") << u"::1]"_s;
        QTest::newRow("mid brackets") << u"a[b].com"_s;
        QTest::newRow("empty brackets") << u"[]"_s;
        QTest::newRow("empty brackets with port") << u"[]:25565"_s;
        QTest::newRow("ipv4 in brackets") << u"[127.0.0.1]"_s;
        QTest::newRow("hostname in brackets") << u"[example.com]"_s;
        QTest::newRow("invalid ipv6 in brackets") << u"[::g]"_s;
        QTest::newRow("garbage after bracket") << u"[::1]foo"_s;
        QTest::newRow("bracket empty port") << u"[::1]:"_s;
        QTest::newRow("bracket port zero") << u"[::1]:0"_s;
        QTest::newRow("bracket port too large") << u"[::1]:65536"_s;
        QTest::newRow("bracket port non-numeric") << u"[::1]:abc"_s;
        QTest::newRow("bracket empty zone") << u"[fe80::1%]"_s;
        QTest::newRow("bracket bad zone char") << u"[fe80::1%eth/0]"_s;
        QTest::newRow("ipv4 octet out of range") << u"256.0.0.1"_s;
        QTest::newRow("ipv4 all 999") << u"999.999.999.999"_s;
        QTest::newRow("ipv4 shorthand") << u"127.1"_s;
        QTest::newRow("ipv4 three octets") << u"1.2.3"_s;
        QTest::newRow("ipv4 leading zero octet") << u"127.0.0.01"_s;
        QTest::newRow("numeric single label") << u"12345"_s;
        QTest::newRow("leading hyphen") << u"-example.com"_s;
        QTest::newRow("trailing hyphen") << u"example-.com"_s;
        QTest::newRow("double dot") << u"a..b.com"_s;
        QTest::newRow("leading dot") << u".example.com"_s;
        QTest::newRow("single dot") << u"."_s;
        QTest::newRow("url scheme") << u"http://example.com"_s;
        QTest::newRow("path slash") << u"example.com/path"_s;
        QTest::newRow("userinfo") << u"user@example.com"_s;
        QTest::newRow("overlong label")
            << QString(QString(64, u'a') + u".com"_s);
        QTest::newRow("overlong hostname")
            << QString(QString(63, u'a') + u'.' + QString(63, u'b') + u'.' +
                       QString(63, u'c') + u'.' + QString(63, u'd'));
    }

    void test_parseStrictInvalid()
    {
        QFETCH(QString, input);

        const auto res = MinecraftServerTarget::parseStrict(input);
        QVERIFY2(!res, qPrintable(QString(u"Unexpectedly accepted: "_s + input)));
        QVERIFY(!res.error().isEmpty());
    }
};

QTEST_GUILESS_MAIN(MinecraftServerTargetTest)

#include "MinecraftServerTarget_test.moc"
