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
        sent_ += written;
        emit bytesWritten(written.size());
        QCoreApplication::sendPostedEvents();
    }
    // The records written so far, by sequence number.
    std::vector<quint32> sequences() const
    {
        std::vector<quint32> result;
        const auto* bytes = reinterpret_cast<const uint8_t*>(sent_.constData());
        for (qsizetype at = 0; at + qsizetype(RECORD_HEADER_SIZE) <= sent_.size();)
        {
            result.push_back(record_get_u32(bytes + at + 8));
            at += RECORD_HEADER_SIZE + record_get_u32(bytes + at + 12);
        }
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
    QByteArray block_, sent_;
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
    // A large picture takes several blocks. Audio waits for it, but not for the picture after it.
    Fixture test;
    test.picture(1, 20000);
    test.picture(2, 20000);
    test.audio(101);
    test.port.finishBlock();
    test.audio(102);
    test.audio(103);
    CHECK((test.finish() == std::vector<quint32>{1, 101, 102, 103, 2}));
}

void audioKeepsItsOrderBehindAWholeBlock()
{
    // The picture went out in one block, so nothing of what is queued has been written.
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
    for (int block = 0; block < 3; ++block) // picture 1, audio 101 and the start of picture 2
        test.port.finishBlock();
    test.audio(102);
    test.audio(103);
    CHECK((test.finish() == std::vector<quint32>{1, 101, 2, 102, 103, 3}));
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
    clearedQueueStartsAfresh();
    if (test::failures)
    {
        std::fprintf(stderr, "%d check(s) failed\n", test::failures);
        return 1;
    }
    std::puts("all write queue tests passed");
    return 0;
}
