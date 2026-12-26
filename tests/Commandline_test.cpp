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

#include <Commandline.h>

using namespace Qt::StringLiterals;

class CommandlineTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_splitArgs_data()
    {
        QTest::addColumn<QString>("args");
        QTest::addColumn<QStringList>("expected");

        QTest::newRow("plain arguments")
            << u"a b c"_s << QStringList{u"a"_s, u"b"_s, u"c"_s};
        QTest::newRow("quoted argument with spaces")
            << u"a \"b c\" d"_s << QStringList{u"a"_s, u"b c"_s, u"d"_s};
        QTest::newRow("windows path without quotes")
            << u"-Dorg.lwjgl.glfw.libname=C:\\Users\\user\\glfw3.dll"_s
            << QStringList{
                   u"-Dorg.lwjgl.glfw.libname=C:\\Users\\user\\glfw3.dll"_s};
        QTest::newRow("windows path in quotes keeps backslashes")
            << u"-Dorg.lwjgl.glfw.libname=\"C:\\Users\\test user\\glfw3.dll\""_s
            << QStringList{
                   u"-Dorg.lwjgl.glfw.libname=C:\\Users\\test user\\glfw3.dll"_s};
        QTest::newRow("fully quoted argument keeps backslashes")
            << u"\"-Dorg.lwjgl.glfw.libname=C:\\Users\\test user\\glfw3.dll\""_s
            << QStringList{
                   u"-Dorg.lwjgl.glfw.libname=C:\\Users\\test user\\glfw3.dll"_s};
        QTest::newRow("windows path in single quotes keeps backslashes")
            << u"-Dfoo='C:\\Users\\test user\\glfw3.dll'"_s
            << QStringList{u"-Dfoo=C:\\Users\\test user\\glfw3.dll"_s};
        QTest::newRow("escaped quotes")
            << u"-Dfoo=\"say \\\"hi\\\" now\""_s
            << QStringList{u"-Dfoo=say \"hi\" now"_s};
        QTest::newRow("double backslash in quotes collapses")
            << u"-Dfoo=\"C:\\\\path\\\\file.dll\""_s
            << QStringList{u"-Dfoo=C:\\path\\file.dll"_s};
    }

    void test_splitArgs()
    {
        QFETCH(QString, args);
        QFETCH(QStringList, expected);

        QCOMPARE(Commandline::splitArgs(args), expected);
    }
};

QTEST_GUILESS_MAIN(CommandlineTest)

#include "Commandline_test.moc"
