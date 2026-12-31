#include "check.h"
#include "common/record.h"
#include "common/ulaw.h"
#include "transport/serial_write_queue.h"
#include <QCoreApplication>
#include <cstdio>
#include <utility>
#include <vector>

namespace {
// Takes one block at a time like NativeSerialWriter; the test decides when the block is written.
class Port : public QIODevice {
  public:
    Port() { open(QIODevice::WriteOnly | QIODevice::Unbuffered); }
    qint64 bytesToWrite() const override { return block_.size(); }
    void finishBlock()
    {
        const auto written = std::exchange(block_, {});
        blocks_.push_back(written);
        sent_ += written;
        emit bytesWritten(written.size());
        QCoreApplication::sendPostedEvents();
    }
    // The records written so far, by sequence number.
    std::vector<quint32> sequences() const { return sequencesIn(sent_); }
    // The same for each write; a write that splits a record gives an empty list.
    std::vector<std::vector<quint32>> blocks() const
    {
        std::vector<std::vector<quint32>> result;
        for (const auto& block : blocks_)
            result.push_back(sequencesIn(block));
        return result;
    }

  protected:
    qint64 readData(char*, qint64) override { return -1; }
    qint64 writeData(const char* data, qint64 size) override
    {
        block_ = QByteArray(data, size);
        return size;
    }

  private:
    static std::vector<quint32> sequencesIn(const QByteArray& data)
    {
        std::vector<quint32> result;
        const auto* bytes = reinterpret_cast<const uint8_t*>(data.constData());
        qsizetype at = 0;
        while (at + qsizetype(RECORD_HEADER_SIZE) <= data.size())
        {
            result.push_back(record_get_u32(bytes + at + 8));
            at += RECORD_HEADER_SIZE + record_get_u32(bytes + at + 12);
        }
        return at == data.size() ? result : std::vector<quint32>{};
    }
    QByteArray block_, sent_;
    std::vector<QByteArray> blocks_;
};

QByteArray record(quint8 type, quint32 sequence, int length)
{
    const QByteArray payload(length, 'x');
    QByteArray out(int(RECORD_HEADER_SIZE) + length, Qt::Uninitialized);
    record_encode(reinterpret_cast<uint8_t*>(out.data()), "TVU1", type, sequence,
                  payload.constData(), size_t(length));
    return out;
}

struct Fixture {
    Port port;
    SerialWriteQueue queue{port};
    void picture(quint32 sequence, int length)
    {
        queue.enqueue(record(VIDEO_FRAME, sequence, length));
    }
    void audio(quint32 sequence)
    {
        queue.enqueue(record(AUDIO_DATA_ULAW, sequence, ULAW_BLOCK_BYTES), -1, true);
    }
    std::vector<quint32> finish()
    {
        while (queue.busy())
            port.finishBlock();
        return port.sequences();
    }
};

void audioKeepsItsOrderBehindAPicture()
{
    // Audio waits for the picture being written, but not for the one after it.
    Fixture test;
    test.picture(1, 20000);
    test.picture(2, 20000);
    test.audio(101);
    test.audio(102);
    test.audio(103);
    CHECK((test.finish() == std::vector<quint32>{1, 101, 102, 103, 2}));
}

void audioKeepsItsOrderBehindAWholeBlock()
{
    Fixture test;
    test.picture(1, 1000);
    test.audio(101);
    test.picture(2, 1000);
    test.audio(102);
    test.audio(103);
    CHECK((test.finish() == std::vector<quint32>{1, 101, 102, 103, 2}));
}

void audioStillPassesPicturesLater()
{
    // Earlier audio is long written; new audio must again go ahead of the pictures that wait.
    Fixture test;
    test.picture(1, 20000);
    test.audio(101);
    test.picture(2, 20000);
    test.picture(3, 20000);
    test.port.finishBlock(); // audio 101 and picture 2 are being written now
    test.audio(102);
    test.audio(103);
    CHECK((test.finish() == std::vector<quint32>{1, 101, 2, 102, 103, 3}));
}

void eachWriteEndsWithAWholePicture()
{
    Fixture test;
    test.picture(1, 10000);
    test.picture(2, 60000);
    test.picture(3, 500);
    test.audio(101);
    test.audio(102);
    test.finish();
    CHECK((test.port.blocks() == std::vector<std::vector<quint32>>{{1}, {101, 102, 2}, {3}}));
}

void clearedQueueStartsAfresh()
{
    Fixture test;
    test.picture(1, 1000);
    test.audio(101);
    test.audio(102);
    test.queue.clear();
    test.port.finishBlock();
    test.picture(2, 1000);
    test.picture(3, 1000);
    test.audio(103);
    test.audio(104);
    CHECK((test.finish() == std::vector<quint32>{1, 2, 103, 104, 3}));
}
} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    audioKeepsItsOrderBehindAPicture();
    audioKeepsItsOrderBehindAWholeBlock();
    audioStillPassesPicturesLater();
    eachWriteEndsWithAWholePicture();
    clearedQueueStartsAfresh();
    if (test::failures)
    {
        std::fprintf(stderr, "%d check(s) failed\n", test::failures);
        return 1;
    }
    std::puts("all write queue tests passed");
    return 0;
}
