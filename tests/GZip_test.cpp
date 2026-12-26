#include <QTest>
#include <QByteArray>

#include <GZip.h>
#include <cstdint>
#include <cstring>
#include <random>

void fib(int& prev, int& cur)
{
    auto ret = prev + cur;
    prev = cur;
    cur = ret;
}

class GZipTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:

    void test_Through()
    {
        // test up to 10 MB
        static constexpr int size = 10 * 1024 * 1024;
        static_assert(size % sizeof(uint32_t) == 0);
        QByteArray random;
        random.resize(size);
        QByteArray compressed;
        QByteArray decompressed;
        std::mt19937 eng(0x506f6c79u);

        // initialize random buffer
        char* data = random.data();
        for (int i = 0; i < size; i += static_cast<int>(sizeof(uint32_t)))
        {
            const uint32_t word = eng();
            std::memcpy(data + i, &word, sizeof(word));
        }

        // initialize fibonacci
        int prev = 1;
        int cur = 1;

        // test if fibonacci long random buffers pass through GZip
        do
        {
            const QByteArray slice =
                QByteArray::fromRawData(random.constData(), cur);
            compressed.clear();
            decompressed.clear();
            QVERIFY(GZip::zip(slice, compressed));
            QVERIFY(GZip::unzip(compressed, decompressed));
            QCOMPARE(decompressed, slice);
            fib(prev, cur);
        } while (cur < size);
    }
};

QTEST_GUILESS_MAIN(GZipTest)

#include "GZip_test.moc"
