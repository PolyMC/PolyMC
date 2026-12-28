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

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QTest>

#include <FileSystem.h>
#include <Json.h>
#include <minecraft/mod/tasks/LocalResourceParseTask.h>

using namespace Qt::StringLiterals;

class MetaComponentParseTest : public QObject
{
    Q_OBJECT

    void doTest(const QString& name)
    {
        const QString source = QFINDTESTDATA("testdata/MetaComponentParse");
        const QString comp_path = FS::pathCombine(source, name);

        const auto doc = Json::requireDocument(comp_path);
        QVERIFY2(bool(doc), doc ? "" : qPrintable(doc.error()));

        const QJsonObject obj = doc.value().object();
        const QJsonValue description_json = obj.value("description"_L1);
        const QJsonValue expected_json = obj.value("expected_output"_L1);

        QVERIFY(!description_json.isUndefined());
        QVERIFY(expected_json.isString());

        const QString expected = expected_json.toString();
        const QString processed =
            ResourcePackUtils::processComponent(description_json);

        QCOMPARE(processed, expected);
    }

private Q_SLOTS:
    void test_parseComponentBasic()
    {
        doTest(u"component_basic.json"_s);
    }
    void test_parseComponentWithFormat()
    {
        doTest(u"component_with_format.json"_s);
    }
    void test_parseComponentWithExtra()
    {
        doTest(u"component_with_extra.json"_s);
    }
    void test_parseComponentWithLink()
    {
        doTest(u"component_with_link.json"_s);
    }
    void test_parseComponentWithMixed()
    {
        doTest(u"component_with_mixed.json"_s);
    }
};

QTEST_GUILESS_MAIN(MetaComponentParseTest)

#include "MetaComponentParse_test.moc"
