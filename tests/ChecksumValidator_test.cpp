// SPDX-License-Identifier: GPL-3.0-only
#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

#include "modplatform/flame/PackManifest.h"
#include "net/ChecksumValidator.h"

using namespace Qt::StringLiterals;

class ChecksumValidatorTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parseAlgorithmAndHex()
    {
        QCOMPARE(Net::ChecksumValidator::parseAlgorithm(u"SHA512"_s).value(),
                 QCryptographicHash::Sha512);
        QCOMPARE(Net::ChecksumValidator::parseAlgorithm(u"sha256"_s).value(),
                 QCryptographicHash::Sha256);
        QCOMPARE(Net::ChecksumValidator::parseAlgorithm(u"sha1"_s).value(),
                 QCryptographicHash::Sha1);
        QCOMPARE(Net::ChecksumValidator::parseAlgorithm(u"md5"_s).value(),
                 QCryptographicHash::Md5);
        QVERIFY(!Net::ChecksumValidator::parseAlgorithm(u"crc32"_s));
        QVERIFY(!Net::ChecksumValidator::parseAlgorithm(QStringView()));

        const QByteArray payload = "hello polymc";
        const QString valid_sha1 = QString::fromLatin1(
            QCryptographicHash::hash(payload, QCryptographicHash::Sha1).toHex());
        QVERIFY(Net::ChecksumValidator::parseHex(QCryptographicHash::Sha1,
                                                 valid_sha1));
        QVERIFY(!Net::ChecksumValidator::parseHex(QCryptographicHash::Sha1,
                                                  valid_sha1.left(10)));
        QString bad_hex = valid_sha1;
        bad_hex[0] = u'z';
        QVERIFY(!Net::ChecksumValidator::parseHex(QCryptographicHash::Sha1,
                                                  bad_hex));
    }

    void validateModes()
    {
        const QByteArray payload = "hello polymc";
        const QByteArray sha1 =
            QCryptographicHash::hash(payload, QCryptographicHash::Sha1);

        // Compute-only mode succeeds and returns the computed digest.
        Net::ChecksumValidator compute_only(QCryptographicHash::Sha1);
        compute_only.init();
        compute_only.write(payload);
        QVERIFY(compute_only.validate());
        QCOMPARE(compute_only.hash(), sha1);

        // Matching expected digest succeeds.
        Net::ChecksumValidator matching(QCryptographicHash::Sha1, sha1);
        matching.init();
        matching.write(payload);
        QVERIFY(matching.validate());

        // Wrong digest fails.
        QByteArray wrong = sha1;
        wrong[0] = static_cast<char>(wrong[0] ^ 0xFF);
        Net::ChecksumValidator mismatch(QCryptographicHash::Sha1, wrong);
        mismatch.init();
        mismatch.write(payload);
        QVERIFY(!mismatch.validate());

        // Empty/truncated expected digest fails strictly when verification is enabled.
        Net::ChecksumValidator empty_expected(QCryptographicHash::Sha1,
                                              QByteArray());
        empty_expected.init();
        empty_expected.write(payload);
        QVERIFY(!empty_expected.validate());
    }

    void flameManifestPrefersSha1OverMd5()
    {
        const QString sha1_hex(40, u'a');
        const QString md5_hex(32, u'b');

        QJsonObject obj;
        obj[u"fileName"_s] = u"example.jar"_s;
        obj[u"downloadUrl"_s] = u"https://example.invalid/example.jar"_s;
        obj[u"hashes"_s] = QJsonArray{
            QJsonObject{{u"algo"_s, 2}, {u"value"_s, md5_hex}},
            QJsonObject{{u"algo"_s, 1}, {u"value"_s, sha1_hex}},
        };

        Flame::File file;
        QVERIFY(file.parseFromObject(obj));
        QCOMPARE(file.hash, sha1_hex);
        QCOMPARE(file.hashAlgorithm, QCryptographicHash::Sha1);

        // Falls back to MD5 when SHA-1 is absent.
        obj[u"hashes"_s] = QJsonArray{
            QJsonObject{{u"algo"_s, 2}, {u"value"_s, md5_hex}},
        };
        Flame::File md5_only;
        QVERIFY(md5_only.parseFromObject(obj));
        QCOMPARE(md5_only.hash, md5_hex);
        QCOMPARE(md5_only.hashAlgorithm, QCryptographicHash::Md5);
    }
};

QTEST_GUILESS_MAIN(ChecksumValidatorTest)

#include "ChecksumValidator_test.moc"
