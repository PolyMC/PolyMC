#include <QSignalSpy>
#include <QString>
#include <QTest>

#include "launch/LogModel.h"

using namespace Qt::StringLiterals;

class LogModelTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void testAppendAndWrap()
    {
        LogModel model;
        model.setMaxLines(3);
        QCOMPARE(model.rowCount(), 0);
        QCOMPARE(model.previousLevel(), MessageLevel::Unknown);
        QVERIFY(model.toPlainText().isEmpty());

        QSignalSpy insert_spy(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy remove_spy(&model, &QAbstractItemModel::rowsRemoved);

        model.append(MessageLevel::Info, u"one"_s);
        QCOMPARE(model.previousLevel(), MessageLevel::Info);
        model.append(MessageLevel::Warning, u"two"_s);
        QCOMPARE(model.previousLevel(), MessageLevel::Warning);
        model.append(MessageLevel::Error, u"three"_s);
        QCOMPARE(model.previousLevel(), MessageLevel::Error);
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(insert_spy.count(), 3);
        QCOMPARE(remove_spy.count(), 0);
        QCOMPARE(model.toPlainText(), u"one\ntwo\nthree\n"_s);
        QCOMPARE(model.data(model.index(1, 0), LogModel::LevelRole).toInt(),
                 static_cast<int>(MessageLevel::Warning));

        model.append(MessageLevel::Debug, u"four"_s);
        QCOMPARE(model.previousLevel(), MessageLevel::Debug);
        model.append(MessageLevel::Fatal, u"five"_s);
        QCOMPARE(model.previousLevel(), MessageLevel::Fatal);
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(remove_spy.count(), 2);
        QCOMPARE(insert_spy.count(), 5);
        QCOMPARE(model.data(model.index(0, 0), Qt::DisplayRole).toString(),
                 u"three"_s);
        QCOMPARE(model.data(model.index(1, 0), Qt::DisplayRole).toString(),
                 u"four"_s);
        QCOMPARE(model.data(model.index(2, 0), Qt::DisplayRole).toString(),
                 u"five"_s);
        QCOMPARE(model.data(model.index(2, 0), LogModel::LevelRole).toInt(),
                 static_cast<int>(MessageLevel::Fatal));
        QCOMPARE(model.toPlainText(), u"three\nfour\nfive\n"_s);
    }

    void testStopOnOverflow()
    {
        LogModel model;
        model.setMaxLines(3);
        model.setStopOnOverflow(true);
        model.setOverflowMessage(u"OVERFLOW_MSG"_s);

        model.append(MessageLevel::Info, u"a"_s);
        model.append(MessageLevel::Info, u"b"_s);
        model.append(MessageLevel::Info, u"c"_s);
        model.append(MessageLevel::Info, u"d"_s);

        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(model.toPlainText(), u"a\nb\nOVERFLOW_MSG\n"_s);
        QCOMPARE(model.data(model.index(2, 0), LogModel::LevelRole).toInt(),
                 static_cast<int>(MessageLevel::Fatal));
    }

    void testClearAndReuse()
    {
        LogModel model;
        model.setMaxLines(3);
        for (int i = 0; i < 5; i++)
        {
            model.append(MessageLevel::Info, QString::number(i));
        }
        QCOMPARE(model.toPlainText(), u"2\n3\n4\n"_s);

        model.clear();
        QCOMPARE(model.rowCount(), 0);
        QCOMPARE(model.previousLevel(), MessageLevel::Unknown);
        QVERIFY(model.toPlainText().isEmpty());

        model.append(MessageLevel::Info, u"x"_s);
        model.append(MessageLevel::Info, u"y"_s);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.toPlainText(), u"x\ny\n"_s);
    }

    void testSetMaxLines()
    {
        LogModel model;
        model.setMaxLines(0);
        model.setMaxLines(-10);
        QCOMPARE(model.getMaxLines(), 1000);

        // Resize while empty
        model.setMaxLines(3);
        QCOMPARE(model.getMaxLines(), 3);

        // Wrap and grow
        for (int i = 0; i < 5; i++)
        {
            model.append(MessageLevel::Info, u"line%1"_s.arg(i));
        }
        QCOMPARE(model.toPlainText(), u"line2\nline3\nline4\n"_s);

        model.setMaxLines(5);
        model.append(MessageLevel::Info, u"line5"_s);
        model.append(MessageLevel::Info, u"line6"_s);
        QCOMPARE(model.rowCount(), 5);
        QCOMPARE(model.toPlainText(),
                 u"line2\nline3\nline4\nline5\nline6\n"_s);

        // Wrap again then shrink below current line count
        model.append(MessageLevel::Info, u"line7"_s);
        QCOMPARE(model.toPlainText(),
                 u"line3\nline4\nline5\nline6\nline7\n"_s);

        QSignalSpy remove_spy(&model, &QAbstractItemModel::rowsRemoved);
        model.setMaxLines(2);
        QCOMPARE(remove_spy.count(), 1);
        QCOMPARE(remove_spy.at(0).at(1).toInt(), 0);
        QCOMPARE(remove_spy.at(0).at(2).toInt(), 2);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.toPlainText(), u"line6\nline7\n"_s);

        model.append(MessageLevel::Info, u"line8"_s);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.toPlainText(), u"line7\nline8\n"_s);
    }
};

QTEST_GUILESS_MAIN(LogModelTest)

#include "LogModel_test.moc"
