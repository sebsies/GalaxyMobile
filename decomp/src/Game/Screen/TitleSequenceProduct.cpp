#include "Game/Screen/TitleSequenceProduct.hpp"
#include "port/port.h"
#include "Game/LiveActor/Nerve.hpp"
#include "Game/Screen/EncouragePal60Window.hpp"
#include "Game/System/GameDataFunction.hpp"
#include "Game/Util/GamePadUtil.hpp"
#include "Game/Util/LayoutUtil.hpp"
#include "Game/Util/NerveUtil.hpp"
#include "Game/Util/ObjUtil.hpp"
#include "Game/Util/SoundUtil.hpp"
#include "Game/Util/SystemUtil.hpp"
#include "Game/Util/TriggerChecker.hpp"
#ifdef TARGET_PC
#include "Game/Screen/LayoutManager.hpp"
#include "Game/Util/MessageUtil.hpp"
#include <nw4r/lyt/textBox.h>
extern "C" int port_has_controller(void);
#endif

namespace {
    static const s32 sPressABAppearFrame = 25;
#ifdef TARGET_PC
    static s32 sLastStartPromptMode = -1;

    void allocTextBoxesRecursive(nw4r::lyt::Pane* pPane, u16 minChars) {
        if (pPane == nullptr) {
            return;
        }
        if (nw4r::lyt::TextBox* pTb = nw4r::ut::DynamicCast< nw4r::lyt::TextBox* >(pPane)) {
            pTb->AllocStringBuffer(minChars);
        }
        for (nw4r::lyt::PaneList::Iterator it = pPane->GetChildList().GetBeginIter(); it != pPane->GetChildList().GetEndIter(); ++it) {
            allocTextBoxesRecursive(&*it, minChars);
        }
    }

    void setStartPromptText(SimpleLayout* pLayout, const wchar_t* pText) {
        if (pLayout == nullptr || pText == nullptr) {
            return;
        }
        u16 len = 0;
        while (pText[len] != L'\0') {
            len++;
        }
        u16 needed = len + 8;
        if (needed < 32) {
            needed = 32;
        }
        if (LayoutManager* pMgr = pLayout->getLayoutManager()) {
            allocTextBoxesRecursive(pMgr->findPaneByName("TxtStart"), needed);
            allocTextBoxesRecursive(pMgr->findPaneByName("ShaStart"), needed);
        }
        MR::setTextBoxMessageRecursive(pLayout, "TxtStart", pText);
        MR::setTextBoxMessageRecursive(pLayout, "ShaStart", pText);
    }

    void syncStartPromptText(SimpleLayout* pLayout, bool force) {
        if (pLayout == nullptr) {
            return;
        }
        const s32 mode = port_has_controller() ? 1 : 0;
        if (!force && mode == sLastStartPromptMode) {
            return;
        }
        sLastStartPromptMode = mode;
        if (mode == 0) {
            setStartPromptText(pLayout, L"Tap the screen");
        } else if (port_is_plus_edition()) {
            setStartPromptText(pLayout, L"Press A");
        } else {
            const wchar_t* pOrig = MR::getLayoutMessageDirect("Layout_PressStartPressAB");
            if (pOrig != nullptr) {
                setStartPromptText(pLayout, pOrig);
            }
        }
    }
#endif
};  // namespace

namespace TitleSequenceProductSub {
    LogoLayout::LogoLayout() : SimpleLayout("\x83\x8d\x83\x53", "TitleLogo", 2, -1) {
        initEffectKeeper(1, "TitleLogo", nullptr);
        kill();
    }
};  // namespace TitleSequenceProductSub

namespace {
    NEW_NERVE(TitleSequenceProductDisplayEncouragePal60Window, TitleSequenceProduct, DisplayEncouragePal60Window);
    NEW_NERVE(TitleSequenceProductBgmPrepare, TitleSequenceProduct, BgmPrepare);
    NEW_NERVE(TitleSequenceProductLogoFadein, TitleSequenceProduct, LogoFadein);
    NEW_NERVE(TitleSequenceProductLogoWait, TitleSequenceProduct, LogoWait);
    NEW_NERVE(TitleSequenceProductLogoDisplay, TitleSequenceProduct, LogoDisplay);
    NEW_NERVE(TitleSequenceProductDecide, TitleSequenceProduct, Decide);
    NEW_NERVE(TitleSequenceProductDead, TitleSequenceProduct, Dead);
};  // namespace

TitleSequenceProduct::TitleSequenceProduct()
    : NerveExecutor(""), mLogoLayout(nullptr), mPressStartLayout(nullptr), mEncouragePal60Window(nullptr), mAButtonChecker(nullptr),
      mBButtonChecker(nullptr) {
    if (MR::isDisplayEncouragePal60Window()) {
        initNerve(GET_NERVE_ANON(TitleSequenceProductDisplayEncouragePal60Window));
    } else {
        initNerve(GET_NERVE_ANON(TitleSequenceProductBgmPrepare));
    }

    mLogoLayout = new TitleSequenceProductSub::LogoLayout();
    mPressStartLayout = new SimpleLayout("Press[A][B]", "PressStart", 1, -1);
    mPressStartLayout->initWithoutIter();
#ifdef TARGET_PC
    ::syncStartPromptText(mPressStartLayout, true);
#endif
    mAButtonChecker = new TriggerChecker();
    mBButtonChecker = new TriggerChecker();
    mIsDisplayEncouragePal60Window = MR::isDisplayEncouragePal60Window();
    mEncouragePal60Window = new EncouragePal60Window();
    mEncouragePal60Window->initWithoutIter();
    mEncouragePal60Window->kill();
}

// FIXME: GPR4 and GPR5 are swapped and missing addi instruction.
#pragma push
#pragma opt_propagation off
void TitleSequenceProduct::exeDisplayEncouragePal60Window() {
    if (MR::isFirstStep(this)) {
        OSTime timeAnnounced = GameDataFunction::getSysConfigFileTimeAnnounced();
        OSTime ticks = OSGetTime();
        s32 day = OSTicksToSeconds(ticks) / (60 * 60 * 24);
        s32 dayAnnounced = OSTicksToSeconds(timeAnnounced) / (60 * 60 * 24);
        dayAnnounced += 100;

        if (timeAnnounced == 0 || ticks < timeAnnounced || dayAnnounced < day) {
            mEncouragePal60Window->appear();
            GameDataFunction::updateSysConfigFileTimeAnnounced();
        }
    }

    if (MR::isDead(mEncouragePal60Window)) {
        setNerve(GET_NERVE_ANON(TitleSequenceProductBgmPrepare));
    }
}
#pragma pop

void TitleSequenceProduct::exeBgmPrepare() {
    if (MR::isFirstStep(this)) {
        MR::startStageBGM("STM_TITLE", true);
    }

    if (MR::isPreparedStageBgm()) {
        setNerve(GET_NERVE_ANON(TitleSequenceProductLogoFadein));
    }
}

void TitleSequenceProduct::exeLogoFadein() {
    if (MR::isFirstStep(this)) {
        mLogoLayout->appear();
        MR::startAnim(mLogoLayout, "Appear", 0);
        MR::unlockStageBGM();
    }

    if (MR::isAnimStopped(mLogoLayout, 0)) {
        setNerve(GET_NERVE_ANON(TitleSequenceProductLogoWait));
    }
}

void TitleSequenceProduct::exeLogoWait() {
    if (MR::isFirstStep(this)) {
        MR::startAnim(mLogoLayout, "Wait", 0);
        MR::emitEffect(mLogoLayout, "TitleLogoLight");
        MR::emitEffect(mLogoLayout, "TitleLogoLightB");
        MR::emitEffect(mLogoLayout, "TitleLogoLightC");
        MR::emitEffect(mLogoLayout, "TitleLogoLightD");
        MR::emitEffect(mLogoLayout, "TitleLogoLightE");
        MR::emitEffect(mLogoLayout, "TitleLogoLightF");
        MR::emitEffect(mLogoLayout, "TitleLogoLightG");
    }

    if (MR::isStep(this, ::sPressABAppearFrame)) {
        setNerve(GET_NERVE_ANON(TitleSequenceProductLogoDisplay));
    }
}

void TitleSequenceProduct::exeLogoDisplay() {
    if (MR::isFirstStep(this)) {
#ifdef TARGET_PC
        ::syncStartPromptText(mPressStartLayout, true);
#endif
        mPressStartLayout->appear();
        MR::startAnim(mPressStartLayout, "Appear", 0);
    }
#ifdef TARGET_PC
    else {
        ::syncStartPromptText(mPressStartLayout, false);
    }
#endif

    if (MR::isAnimStopped(mPressStartLayout, 0)) {
        MR::startAnim(mPressStartLayout, "Wait", 0);
    }

    mAButtonChecker->update(MR::testCorePadButtonA(WPAD_CHAN0));
    mBButtonChecker->update(MR::testCorePadButtonB(WPAD_CHAN0));

    bool triggered = false;
#ifdef TARGET_PC
    if (port_is_plus_edition()) {
        triggered = mAButtonChecker->getLevel();
    } else {
        triggered = (mAButtonChecker->getLevel() && mBButtonChecker->getLevel());
    }
#else
    triggered = (mAButtonChecker->getLevel() && mBButtonChecker->getLevel());
#endif

    if (triggered) {
        MR::stopStageBGM(75);
        MR::startSystemSE("SE_SY_GAME_START");
        MR::startCSSound("CS_CLICK_CLOSE", nullptr, 0);
        MR::tryRumblePadMiddle(this, WPAD_CHAN0);
        setNerve(GET_NERVE_ANON(TitleSequenceProductDecide));
    } else {
        updateButtonReaction(mAButtonChecker, "ReactionA");
        updateButtonReaction(mBButtonChecker, "ReactionB");
        updatePressStartReaction();
    }
}

void TitleSequenceProduct::exeDecide() {
    if (MR::isFirstStep(this)) {
        MR::startAnim(mLogoLayout, "Decide", 0);
        MR::deleteEffectAll(mLogoLayout);
        MR::startAnim(mPressStartLayout, "End", 0);
    }

    if (MR::isAnimStopped(mLogoLayout, 0) && MR::isAnimStopped(mPressStartLayout, 0)) {
        setNerve(GET_NERVE_ANON(TitleSequenceProductDead));
    }
}

void TitleSequenceProduct::exeDead() {
    if (MR::isFirstStep(this)) {
        mLogoLayout->kill();
        mPressStartLayout->kill();

        if (mIsDisplayEncouragePal60Window) {
            mEncouragePal60Window->kill();
        }
    }
}

void TitleSequenceProduct::appear() {
    if (mIsDisplayEncouragePal60Window) {
        setNerve(GET_NERVE_ANON(TitleSequenceProductDisplayEncouragePal60Window));
    } else {
        setNerve(GET_NERVE_ANON(TitleSequenceProductBgmPrepare));
    }
}

void TitleSequenceProduct::kill() {
    setNerve(GET_NERVE_ANON(TitleSequenceProductDead));
}

bool TitleSequenceProduct::isActive() const {
    return !isNerve(GET_NERVE_ANON(TitleSequenceProductDead));
}

void TitleSequenceProduct::updateButtonReaction(TriggerChecker* pButtonChecker, const char* pAnimName) {
    if (pButtonChecker->getOnTrigger()) {
        MR::startAnim(mLogoLayout, pAnimName, 1);
        MR::setAnimFrameAndStop(mLogoLayout, 0.0f, 1);
    } else if (pButtonChecker->getOffTrigger()) {
        MR::startAnim(mLogoLayout, pAnimName, 1);
    }
}

void TitleSequenceProduct::updatePressStartReaction() {
    if (mAButtonChecker->getOnTrigger()) {
        MR::startAnim(mPressStartLayout, "ButtonReaction", 0);
    } else if (mBButtonChecker->getOnTrigger()) {
        MR::startAnim(mPressStartLayout, "ButtonReaction", 0);
    }
}
