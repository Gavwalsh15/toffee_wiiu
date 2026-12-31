#include "check.h"
#include "stream/stream_state.h"

namespace {
using stream::PictureSizeControl;
constexpr int SharpestQp = 8;
constexpr qsizetype Kb = 1024;

PictureSizeControl started()
{
    PictureSizeControl control;
    control.begin(SharpestQp);
    return control;
}

void largeIdrSetsTheNextQp()
{
    auto control = started();
    control.encoded(22 * Kb, true, 44);
    CHECK(control.qp() == 44);
}

void smallIdrLeavesRoomForASharperPicture()
{
    auto control = started();
    control.encoded(1 * Kb, true, 36);
    CHECK(control.qp() == 24);
    control.encoded(100, true, 36);
    CHECK(control.qp() >= SharpestQp && control.qp() < 24);
}

void stillPictureGetsSharp()
{
    auto control = started();
    control.encoded(22 * Kb, true, 44);
    int pictures = 0;
    for (; control.qp() > SharpestQp && pictures < 100; ++pictures)
        control.encoded(500, false, control.qp());
    CHECK(control.qp() == SharpestQp);
    CHECK(pictures < 40);
}

void overspendingIsRemembered()
{
    auto control = started();
    control.encoded(20 * Kb, false, SharpestQp);
    CHECK(control.qp() == SharpestQp);
    control.encoded(20 * Kb, false, SharpestQp);
    const int raised = control.qp();
    CHECK(raised > SharpestQp);
    control.encoded(9 * Kb, false, raised);
    CHECK(control.qp() > raised);
}

void recoversSoonAfterALongHeavyScene()
{
    auto control = started();
    for (int i = 0; i < 600; ++i)
        control.encoded(12 * Kb, false, control.qp());
    CHECK(control.qp() == toffee::video::MAX_PICTURE_QP);
    for (int i = 0; i < 10; ++i)
        control.encoded(1 * Kb, false, control.qp());
    CHECK(control.qp() < toffee::video::MAX_PICTURE_QP);
}

void steadyPicturesKeepTheirQp()
{
    auto control = started();
    control.encoded(4 * Kb, true, 30);
    const int qp = control.qp();
    for (int i = 0; i < 100; ++i)
        control.encoded(6 * Kb, false, control.qp());
    CHECK(control.qp() == qp);
}
} // namespace

int main()
{
    largeIdrSetsTheNextQp();
    smallIdrLeavesRoomForASharperPicture();
    stillPictureGetsSharp();
    overspendingIsRemembered();
    recoversSoonAfterALongHeavyScene();
    steadyPicturesKeepTheirQp();
    return test::failures ? 1 : 0;
}
