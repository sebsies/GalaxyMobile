#include "Game/Screen/ProloguePictureBook.hpp"
#include "Game/LiveActor/Nerve.hpp"
#include "Game/Screen/IconAButton.hpp"
#include "Game/Util/GamePadUtil.hpp"
#include "Game/Util/LayoutUtil.hpp"
#include "Game/Util/ObjUtil.hpp"
#include "Game/Util/SoundUtil.hpp"
#include <JSystem/J3DGraphAnimator/J3DAnimation.hpp>
#ifdef TARGET_PC
#include "Game/Screen/LayoutCoreUtil.hpp"
#include "Game/Util/ScreenUtil.hpp"
extern "C" int port_has_controller(void);
extern "C" int port_skip_fast_forwarding(void);
extern "C" void port_game_set_storybook_state(int active, int waitingForTap, float normX, float normY);
#endif

namespace {
    static s32 sBookPageInfo[] = {0, 350, 700, 1050, 1400, 1748, -1};
#ifdef TARGET_PC
    void updateStorybookOverlayState(ProloguePictureBook* pBook, bool active, bool waitTap) {
        f32 nx = 0.773f;
        f32 ny = 0.50f;
        if (active && pBook != nullptr) {
            nw4r::lyt::Pane* pPane = MR::getPane(pBook, "AButtonPosition");
            if (pPane != nullptr) {
                TVec2f screenPos(0.0f, 0.0f);
                MR::convertPaneLocalPosToScreenPos(&screenPos, pPane, TVec2f(0.0f, 0.0f));
                f32 sw = static_cast< f32 >(MR::getScreenWidth());
                f32 sh = static_cast< f32 >(MR::getScreenHeight());
                if (sw > 1.0f && sh > 1.0f) {
                    nx = screenPos.x / sw;
                    ny = screenPos.y / sh;
                }
            }
        }
        port_game_set_storybook_state(active ? 1 : 0, waitTap ? 1 : 0, nx, ny);
    }
#endif
}  // namespace

namespace NrvProloguePictureBook {
    NEW_NERVE(ProloguePictureBookActive, ProloguePictureBook, Active);
    NEW_NERVE(ProloguePictureBookPlaying, ProloguePictureBook, Playing);
    NEW_NERVE(ProloguePictureBookKeyWait, ProloguePictureBook, KeyWait);
    NEW_NERVE(ProloguePictureBookEnd, ProloguePictureBook, End);
}  // namespace NrvProloguePictureBook

ProloguePictureBook::ProloguePictureBook() : LayoutActor("\x83\x76\x83\x8d\x83\x8d\x81\x5b\x83\x4f\x82\xcc\x8a\x47\x96\x7b", true), mIconAButton(), mPage() {
}

void ProloguePictureBook::init(const JMapInfoIter& rIter) {
    MR::connectToSceneLayout(this);
    initLayoutManager("PrologueDemo", 1);
    initNerve(GET_NERVE(ProloguePictureBook, ProloguePictureBookPlaying));

    mIconAButton = MR::createAndSetupIconAButton(this, true, false);

    kill();
}

void ProloguePictureBook::appear() {
    LayoutActor::appear();
    MR::requestMovementOn(mIconAButton);
    MR::startAnim(this, "Prologue", 0);
    setNerve(GET_NERVE(ProloguePictureBook, ProloguePictureBookPlaying));
#ifdef TARGET_PC
    ::updateStorybookOverlayState(this, true, false);
#endif
}

void ProloguePictureBook::kill() {
    LayoutActor::kill();
    mIconAButton->kill();
#ifdef TARGET_PC
    port_game_set_storybook_state(0, 0, 0.773f, 0.50f);
#endif
}

void ProloguePictureBook::exeActive() {
    J3DFrameCtrl* animCtrl = MR::getAnimCtrl(this, 0);

    if (MR::isAnimStopped(this, 0)) {
        setNerve(GET_NERVE(ProloguePictureBook, ProloguePictureBookEnd));
    }
}

void ProloguePictureBook::exePlaying() {
    J3DFrameCtrl* animCtrl = MR::getAnimCtrl(this, 0);

#ifdef TARGET_PC
    if (port_skip_fast_forwarding() != 0) {
        mIconAButton->kill();
        ::updateStorybookOverlayState(this, false, false);
        animCtrl->setRate(1.0f);
        setNerve(GET_NERVE(ProloguePictureBook, ProloguePictureBookEnd));
        return;
    }
#endif

    if (MR::isAnimStopped(this, 0)) {
        setNerve(GET_NERVE(ProloguePictureBook, ProloguePictureBookEnd));
    } else {
        int index = mPage + 1;

        if (::sBookPageInfo[index] < 0) {
            return;
        }

        MR::testSystemPadTriggerDecide();

        if (::sBookPageInfo[index] > static_cast< s32 >(animCtrl->getFrame())) {
            return;
        }

        animCtrl->setFrame(::sBookPageInfo[index] - 1.0f);

        setNerve(GET_NERVE(ProloguePictureBook, ProloguePictureBookKeyWait));
    }
}

void ProloguePictureBook::exeKeyWait() {
    J3DFrameCtrl* animCtrl = MR::getAnimCtrl(this, 0);
#ifdef TARGET_PC
    if (port_skip_fast_forwarding() != 0) {
        mIconAButton->kill();
        ::updateStorybookOverlayState(this, false, false);
        animCtrl->setRate(1.0f);
        setNerve(GET_NERVE(ProloguePictureBook, ProloguePictureBookEnd));
        return;
    }
    const bool hasPad = (port_has_controller() != 0);
#endif

    if (MR::isFirstStep(this)) {
#ifdef TARGET_PC
        if (hasPad) {
            mIconAButton->openWithoutMessage();
        } else {
            mIconAButton->kill();
        }
#else
        mIconAButton->openWithoutMessage();
#endif
        animCtrl->setRate(0.0f);
    }
#ifdef TARGET_PC
    else {
        if (hasPad && !mIconAButton->isOpen()) {
            mIconAButton->openWithoutMessage();
        } else if (!hasPad && mIconAButton->isOpen()) {
            mIconAButton->kill();
        }
    }
#endif

    if (MR::testCorePadTriggerA(WPAD_CHAN0)) {
        MR::startSystemSE("SE_SY_TALK_FOCUS_ITEM");
#ifdef TARGET_PC
        if (mIconAButton->isOpen()) {
            mIconAButton->term();
        }
        ::updateStorybookOverlayState(this, true, false);
#else
        mIconAButton->term();
#endif

        mPage++;
        animCtrl->setRate(1.0f);

        setNerve(GET_NERVE(ProloguePictureBook, ProloguePictureBookPlaying));
    }
}

void ProloguePictureBook::exeEnd() {
}

bool ProloguePictureBook::isEnd() const {
    return isNerve(GET_NERVE(ProloguePictureBook, ProloguePictureBookEnd));
}

void ProloguePictureBook::control() {
    MR::setLayoutScalePosAtPaneScaleTrans(mIconAButton, this, "AButtonPosition");
#ifdef TARGET_PC
    const bool waiting = isNerve(GET_NERVE(ProloguePictureBook, ProloguePictureBookKeyWait));
    ::updateStorybookOverlayState(this, !MR::isDead(this) && !isEnd(), waiting);
#endif
}
