#include "check.h"
#include "common/bridge_record.h"
#include "stream/protocol.h"
#include <cstdio>

namespace {
// What the bridge reports, as it arrives over USB.
class Bridge {
  public:
    Bridge()
    {
        send(BRIDGE_STREAM_READY, stream::Profile);
        CHECK(host.chooseIdr(0, false)); // every stream starts with an IDR
        send(BRIDGE_IDR_SENT, 0);
        send(BRIDGE_FRAME_DONE, 0);
    }
    void send(std::uint8_t type, std::uint32_t sequence = 0)
    {
        std::uint8_t out[RECORD_HEADER_SIZE + BRIDGE_MAX_PAYLOAD];
        const auto size = bridge_encode(out, type, sequence, nullptr, 0);
        host.consume(QByteArray(reinterpret_cast<char*>(out), qsizetype(size)));
    }
    stream::Feedback host;
};

void requestGetsOneIdr()
{
    Bridge bridge;
    CHECK(!bridge.host.chooseIdr(1, false));
    bridge.send(BRIDGE_IDR_REQUEST);
    bridge.send(BRIDGE_IDR_REQUEST); // before the next picture, so both share its IDR
    CHECK(bridge.host.chooseIdr(2, false));
    CHECK(!bridge.host.chooseIdr(3, false));
    bridge.send(BRIDGE_IDR_SENT, 2);
    CHECK(!bridge.host.chooseIdr(4, false));
    CHECK(bridge.host.requests == 2);
}

// The GamePad can lose a part of the IDR itself. Its request is then ahead of BRIDGE_IDR_SENT.
void requestWhileAnIdrIsOnItsWay()
{
    Bridge bridge;
    bridge.send(BRIDGE_IDR_REQUEST);
    CHECK(bridge.host.chooseIdr(1, false));
    bridge.send(BRIDGE_IDR_REQUEST);
    CHECK(!bridge.host.chooseIdr(2, false)); // one IDR at a time
    bridge.send(BRIDGE_IDR_SENT, 1);
    bridge.send(BRIDGE_FRAME_DONE, 1);
    CHECK(bridge.host.chooseIdr(3, false));
    bridge.send(BRIDGE_IDR_SENT, 3);
    CHECK(!bridge.host.chooseIdr(4, false));
}

// The encoder also sends an IDR of its own, for a picture that would be too large.
void requestWhileAnUnaskedIdrIsOnItsWay()
{
    Bridge bridge;
    CHECK(!bridge.host.chooseIdr(1, false));
    bridge.send(BRIDGE_IDR_REQUEST);
    bridge.send(BRIDGE_IDR_SENT, 1);
    CHECK(bridge.host.chooseIdr(2, false));
}

// The bridge could not send the IDR: no BRIDGE_IDR_SENT, only BRIDGE_FRAME_DONE.
void failedIdrIsRepeated()
{
    Bridge bridge;
    bridge.send(BRIDGE_IDR_REQUEST);
    CHECK(bridge.host.chooseIdr(1, false));
    bridge.send(BRIDGE_FRAME_DONE, 1);
    CHECK(bridge.host.chooseIdr(2, false));
}
} // namespace

int main()
{
    requestGetsOneIdr();
    requestWhileAnIdrIsOnItsWay();
    requestWhileAnUnaskedIdrIsOnItsWay();
    failedIdrIsRepeated();
    if (test::failures)
    {
        std::fprintf(stderr, "%d check(s) failed\n", test::failures);
        return 1;
    }
    std::puts("recovery test passed");
    return 0;
}
