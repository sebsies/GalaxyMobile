#include "Game/Screen/PauseMenu.hpp"
#include "Game/LiveActor/Nerve.hpp"
#include "Game/Screen/ButtonPaneController.hpp"
#include "Game/Screen/LayoutManager.hpp"
#include "Game/Screen/LuigiLetter.hpp"
#include "Game/Screen/SysInfoWindow.hpp"
#include "Game/System/GalaxyStatusAccessor.hpp"
#include "Game/System/GameSequenceFunction.hpp"
#include "Game/Util/EventUtil.hpp"
#include "Game/Util/GamePadUtil.hpp"
#include "Game/Util/LayoutUtil.hpp"
#include "Game/Util/MessageUtil.hpp"
#include "Game/Util/ObjUtil.hpp"
#include "Game/Util/SceneUtil.hpp"
#include "Game/Util/ScreenUtil.hpp"
#include "Game/Util/SequenceUtil.hpp"
#include "Game/Util/SoundUtil.hpp"
#ifdef TARGET_PC
#include <nw4r/lyt/pane.h>
#include <nw4r/lyt/textBox.h>
#endif

#ifdef TARGET_PC
extern "C" void port_open_settings_from_pause(int openWarp);
extern "C" int port_is_settings_open(void);
#endif

namespace {
    const s32 cBackSequenceFadeFrame = 90;
#ifdef TARGET_PC
    // Scale the parent BackButton group uniformly (0.75x) so three real
    // PauseMenu.arc buttons fit symmetrically inside the open gap (+77 .. -123)
    // between PicStagebase and PicStagebase1 without overriding Button1/Button2
    // hover/decide scale animations (1.00 -> 1.15 -> 1.00 -> 1.05 -> 1.00).
    //   Row 1 (BackUp):   y = +40.0  -> local +53.333f  (+66.4 .. +13.6)
    //   Row 2 (BackDown): y = -23.0  -> local -30.667f  (+3.4  .. -49.4)
    //   Row 3 (Extra):    y = -86.0  -> local -114.667f (-59.6 .. -112.4)
    const f32 cPauseBtnGroupScale = 0.75f;
    const f32 cBackUpLocalY = 40.0f / cPauseBtnGroupScale;
    const f32 cBackDownLocalY = -23.0f / cPauseBtnGroupScale;
    const f32 cExtraRowLocalY = -86.0f / cPauseBtnGroupScale;
    const f32 cExtraPlusLocalX = 90.2f; // (76+64)*1.10*0.75 = 115.5 wide, 19.8 gap -> outer edges +/-125.4 (clear even at 1.15x hover)
    const f32 cExtraPlusCenterW = 76.0f;
    const f32 cExtraPlusCapX = cExtraPlusCenterW * 0.5f;
    const f32 cExtraPlusBoxW = 140.0f;

    void setPaneWidth(LayoutActor* pActor, const char* pName, f32 width) {
        nw4r::lyt::Pane* pPane = pActor->getLayoutManager()->getPane(pName);
        if (pPane != nullptr) {
            pPane->mSize.width = width;
        }
    }

    void setPanePosXY(LayoutActor* pActor, const char* pName, f32 x, f32 y) {
        nw4r::lyt::Pane* pPane = pActor->getLayoutManager()->getPane(pName);
        if (pPane != nullptr) {
            pPane->mTranslate.x = x;
            pPane->mTranslate.y = y;
        }
    }

    void allocTextBoxesRecursive(nw4r::lyt::Pane* pPane, u16 minChars) {
        if (nw4r::lyt::TextBox* pTb = nw4r::ut::DynamicCast< nw4r::lyt::TextBox* >(pPane)) {
            pTb->AllocStringBuffer(minChars);
        }
        for (nw4r::lyt::PaneList::Iterator it = pPane->GetChildList().GetBeginIter(); it != pPane->GetChildList().GetEndIter(); ++it) {
            allocTextBoxesRecursive(&*it, minChars);
        }
    }

    void setExtraButtonLabel(LayoutActor* pActor, const char* pPaneName, const wchar_t* pLabel) {
        nw4r::lyt::Pane* pPane = pActor->getLayoutManager()->getPane(pPaneName);
        if (pPane == nullptr || pLabel == nullptr) {
            return;
        }
        u16 len = 0;
        while (pLabel[len] != L'\0') {
            len++;
        }
        u16 needed = len + 8;
        if (needed < 32) {
            needed = 32;
        }
        allocTextBoxesRecursive(pPane, needed);
        MR::setTextBoxMessageRecursive(pActor, pPaneName, pLabel);
    }

    void setPanePosX(LayoutActor* pActor, const char* pName, f32 x) {
        nw4r::lyt::Pane* pPane = pActor->getLayoutManager()->getPane(pName);
        if (pPane != nullptr) {
            pPane->mTranslate.x = x;
        }
    }

    void narrowButtonPane(LayoutActor* pActor, const char* pSuffix) {
        char buf[24];
        snprintf(buf, sizeof(buf), "BoxButton%s", pSuffix);
        setPaneWidth(pActor, buf, cExtraPlusBoxW);
        snprintf(buf, sizeof(buf), "Txt%s", pSuffix);
        setPaneWidth(pActor, buf, cExtraPlusBoxW);
        snprintf(buf, sizeof(buf), "Sha%s", pSuffix);
        setPaneWidth(pActor, buf, cExtraPlusBoxW);

        static const char* const kCenters[4] = {"ShaCButton", "PicCFrame", "PicCButton", "PicCShine"};
        static const char* const kRights[4]  = {"ShaRButton", "PicRFrame", "PicRButton", "PicRShine"};
        static const char* const kLefts[4]   = {"ShaLButton", "PicLFrame", "PicLButton", "PicLShine"};
        for (s32 i = 0; i < 4; i++) {
            snprintf(buf, sizeof(buf), "%s%s", kCenters[i], pSuffix);
            setPaneWidth(pActor, buf, cExtraPlusCenterW);
            snprintf(buf, sizeof(buf), "%s%s", kRights[i], pSuffix);
            setPanePosX(pActor, buf, cExtraPlusCapX);
            snprintf(buf, sizeof(buf), "%s%s", kLefts[i], pSuffix);
            setPanePosX(pActor, buf, -cExtraPlusCapX);
        }
    }

    class PauseMenuExtraButtons : public LayoutActor {
    public:
        PauseMenuExtraButtons()
            : LayoutActor("PauseMenuExtra", true), mBtnSettings(nullptr), mBtnWarp(nullptr) {
        }

        virtual void init(const JMapInfoIter&) {
            initLayoutManager("PauseMenu", 1);
            MR::hidePaneRecursive(this, "BG");
            MR::hidePaneRecursive(this, "PicStagebase");
            MR::hidePaneRecursive(this, "PicStagebase1");
            MR::hidePaneRecursive(this, "Stars");
            MR::hidePaneRecursive(this, "Counter");
            MR::hidePaneRecursive(this, "LetterButton");

            setPanePosXY(this, "BackButton", 0.0f, 0.0f);
            MR::setPaneScale(this, cPauseBtnGroupScale, cPauseBtnGroupScale, "BackButton");

            mBtnSettings = new ButtonPaneController(this, "NBackUp", "BoxButton1", 0, true);
            mBtnSettings->_22 = false;
            setExtraButtonLabel(this, "NBackUp", L"Settings");

            if (port_is_plus_edition()) {
                mBtnWarp = new ButtonPaneController(this, "NBackDown", "BoxButton2", 0, true);
                mBtnWarp->_22 = false;
                setExtraButtonLabel(this, "NBackDown", L"Warp");
                narrowButtonPane(this, "1");
                narrowButtonPane(this, "2");
                setPanePosXY(this, "BackUp", -cExtraPlusLocalX, cExtraRowLocalY);
                setPanePosXY(this, "BackDown", cExtraPlusLocalX, cExtraRowLocalY);
            } else {
                MR::hidePaneRecursive(this, "NBackDown");
                setPanePosXY(this, "BackUp", 0.0f, cExtraRowLocalY);
            }

            MR::connectToSceneLayoutOnPauseMovementCalcAnim(this);
        }

        virtual void control() {
            if (mBtnSettings != nullptr) {
                mBtnSettings->update();
            }
            if (mBtnWarp != nullptr) {
                mBtnWarp->update();
            }
        }

        void appearButtons() {
            LayoutActor::appear();
            if (mBtnSettings != nullptr) {
                mBtnSettings->appear();
            }
            if (mBtnWarp != nullptr) {
                mBtnWarp->appear();
            }
        }

        void disappearButtons() {
            if (mBtnSettings != nullptr) {
                mBtnSettings->disappear();
            }
            if (mBtnWarp != nullptr) {
                mBtnWarp->disappear();
            }
        }

        void forceToWait() {
            if (mBtnSettings != nullptr) {
                mBtnSettings->forceToWait();
            }
            if (mBtnWarp != nullptr) {
                mBtnWarp->forceToWait();
            }
        }

        bool isAppearing() const {
            return (mBtnSettings != nullptr && mBtnSettings->isAppearing()) ||
                   (mBtnWarp != nullptr && mBtnWarp->isAppearing());
        }

        bool isHidden() const {
            return (mBtnSettings == nullptr || mBtnSettings->isHidden()) &&
                   (mBtnWarp == nullptr || mBtnWarp->isHidden());
        }

        bool isPointingTrigger() const {
            return (mBtnSettings != nullptr && mBtnSettings->isPointingTrigger()) ||
                   (mBtnWarp != nullptr && mBtnWarp->isPointingTrigger());
        }

        bool trySelect() {
            if (mBtnSettings != nullptr && mBtnSettings->trySelect()) {
                return true;
            }
            if (mBtnWarp != nullptr && mBtnWarp->trySelect()) {
                return true;
            }
            return false;
        }

        bool isSelected() const {
            return (mBtnSettings != nullptr && mBtnSettings->mIsSelected) ||
                   (mBtnWarp != nullptr && mBtnWarp->mIsSelected);
        }

        bool isTimingForSelectedSe() const {
            return (mBtnSettings != nullptr && mBtnSettings->mIsSelected && mBtnSettings->isTimingForSelectedSe()) ||
                   (mBtnWarp != nullptr && mBtnWarp->mIsSelected && mBtnWarp->isTimingForSelectedSe());
        }

        bool isDecidedWait() const {
            return (mBtnSettings != nullptr && mBtnSettings->mIsSelected && mBtnSettings->isDecidedWait()) ||
                   (mBtnWarp != nullptr && mBtnWarp->mIsSelected && mBtnWarp->isDecidedWait());
        }

        int selectedAction() const {
            if (mBtnWarp != nullptr && mBtnWarp->mIsSelected) {
                return 1; // Warp
            }
            return 0; // Settings
        }

        ButtonPaneController* mBtnSettings;
        ButtonPaneController* mBtnWarp;
    };

    struct ExtraSlot {
        const PauseMenu* owner;
        PauseMenuExtraButtons* extra;
    };
    ExtraSlot sExtraSlots[4] = {};

    PauseMenuExtraButtons* getExtra(const PauseMenu* owner) {
        for (s32 i = 0; i < 4; i++) {
            if (sExtraSlots[i].owner == owner) {
                return sExtraSlots[i].extra;
            }
        }
        return nullptr;
    }

    void setExtra(const PauseMenu* owner, PauseMenuExtraButtons* extra) {
        for (s32 i = 0; i < 4; i++) {
            if (sExtraSlots[i].owner == owner) {
                sExtraSlots[i].extra = extra;
                return;
            }
        }
        for (s32 i = 0; i < 4; i++) {
            if (sExtraSlots[i].owner == nullptr) {
                sExtraSlots[i].owner = owner;
                sExtraSlots[i].extra = extra;
                return;
            }
        }
        sExtraSlots[0].owner = owner;
        sExtraSlots[0].extra = extra;
    }
#endif

    bool isInvalidBackAstroDome() {
        return !MR::isOnGameEventFlagUseAstroDome() || (MR::isStageAstroLocation() && !MR::isEqualStageName("HeavensDoorGalaxy"));
    }

    bool isStageHideScenarioTitle() {
        return MR::isStageBeginPrologueEvent() || MR::isStageAstroLocation();
    }
}  // namespace

namespace NrvPauseMenu {
    NEW_NERVE(PauseMenuNrvSelecting, PauseMenu, Selecting);
    NEW_NERVE(PauseMenuNrvDecided, PauseMenu, Decided);
    NEW_NERVE(PauseMenuNrvDisappear, PauseMenu, Disappear);
    NEW_NERVE(PauseMenuNrvConfirm, PauseMenu, Confirm);
    NEW_NERVE(PauseMenuNrvGameDataSave, PauseMenu, GameDataSave);
    NEW_NERVE(PauseMenuNrvLuigiLetter, PauseMenu, LuigiLetter);
}  // namespace NrvPauseMenu

PauseMenu::PauseMenu()
    : LayoutActor("\x83\x7c\x81\x5b\x83\x59\x83\x81\x83\x6a\x83\x85\x81\x5b", true), _20(), _24(), _28(0.0f, 50.0f), _30(), mLuigiLetter(), _38(), mStageTitleOffset(0.0f, 39.0f),
      mCoinNumPos(0.0f, 0.0f), mStarPieceNumPos(0.0f, 0.0f), _54(true) {
}

void PauseMenu::init(const JMapInfoIter& rIter) {
    initLayoutManager("PauseMenu", 1);
    MR::createAndAddPaneCtrl(this, "BG", 1);
    MR::createAndAddPaneCtrl(this, "PicStagebase", 1);
    MR::createAndAddPaneCtrl(this, "PicStagebase1", 1);
    MR::createAndAddPaneCtrl(this, "Counter", 1);
    MR::createAndAddPaneCtrl(this, "Stars", 2);
    MR::createAndAddPaneCtrl(this, "Coin", 1);
    MR::createAndAddPaneCtrl(this, "Piece", 1);
    MR::setFollowPos(&mCoinNumPos, this, "Coin");
    MR::setFollowTypeReplace(this, "Coin");
    MR::setFollowPos(&mStarPieceNumPos, this, "Piece");
    MR::setFollowTypeReplace(this, "Piece");

    if (::isStageHideScenarioTitle()) {
        const char* pPaneName = "ShaStageTitle";

        MR::createAndAddPaneCtrl(this, pPaneName, 1);
        MR::setFollowPos(&mStageTitleOffset, this, pPaneName);
        MR::setFollowTypeAdd(this, pPaneName);
    }

    MR::connectToSceneLayoutOnPause(this);

    _20 = new ButtonPaneController(this, "NBackUp", "BoxButton1", 0, true);
    _20->_22 = false;

    _24 = new ButtonPaneController(this, "NBackDown", "BoxButton2", 0, true);
    _24->_22 = false;
#ifdef TARGET_PC
    // Scale the parent BackButton group uniformly (0.75x) and position BackUp/BackDown
    // cleanly inside the open gap (+77 .. -123) without touching Button1/Button2 animations.
    setPanePosXY(this, "BackButton", 0.0f, 0.0f);
    MR::setPaneScale(this, cPauseBtnGroupScale, cPauseBtnGroupScale, "BackButton");
    setPanePosXY(this, "BackUp", 0.0f, cBackUpLocalY);
    setPanePosXY(this, "BackDown", 0.0f, cBackDownLocalY);

    PauseMenuExtraButtons* pExtra = new PauseMenuExtraButtons();
    pExtra->initWithoutIter();
    setExtra(this, pExtra);
#endif

    MR::setTextBoxGameMessageRecursive(this, "NBackDown", ::isInvalidBackAstroDome() ? "PauseMenu_ButtonEndGame" : "PauseMenu_ButtonBackAstroDome");

    if (MR::isEqualStageName("AstroDome")) {
        MR::setTextBoxMessageRecursive(this, "ShaStageTitle", MR::getCurrentScenarioNameOnCurrentLanguage());
    } else {
        MR::setTextBoxMessageRecursive(this, "ShaStageTitle", MR::getCurrentGalaxyNameOnCurrentLanguage());
    }

    if (::isStageHideScenarioTitle()) {
        MR::hidePaneRecursive(this, "ScenarioTitle");
    } else {
        MR::setTextBoxMessageRecursive(this, "ScenarioTitle", MR::getCurrentScenarioNameOnCurrentLanguage());
    }

    updateStarPane();

    _30 = MR::createSysInfoWindow();

    MR::connectToSceneLayoutOnPause(_30);

    if (MR::getLuigiLetterGalaxyName()) {
        mLuigiLetter = MR::createLuigiLetterForMenu();
        mLuigiLetter->initWithoutIter();

        _38 = new ButtonPaneController(this, "LetterButton", "BoxButton3", 0, true);
        _38->_22 = false;
    } else {
        MR::hidePaneRecursive(this, "LetterButton");
    }

    initNerve(GET_NERVE(PauseMenu, PauseMenuNrvSelecting));
}

void PauseMenu::appear() {
    s32 coinNum = MR::getCoinNum();
    s32 starPieceNum = MR::getStarPieceNum();

    _54 = MR::isActiveDefaultGameLayout();

    if (_54) {
        MR::deactivateDefaultGameLayout();
    }

    MR::setTextBoxNumberRecursive(this, "ShaStarNum", MR::getPowerStarNum());
    MR::setTextBoxNumberRecursive(this, "ShaMarioNum", MR::getPlayerLeft());
    MR::setTextBoxNumberRecursive(this, "ShaCoinNum", coinNum);
    MR::setTextBoxNumberRecursive(this, "ShaPieceNum", starPieceNum);
    MR::setTextBoxGameMessageRecursive(this, "ShaMario", "PlayerLeft");

    wchar_t starPieceMessage[3];

    starPieceMessage[0] = MR::isStageAstroLocation() ? 0x57 : 0x3B;
    starPieceMessage[1] = 0x40;
    starPieceMessage[2] = '\0';

    MR::setTextBoxMessageRecursive(this, "ShaPiece", starPieceMessage);
    startPaneAnimWithoutButton("Appear");
    _20->appear();

    if (_24 != nullptr) {
        _24->appear();
    }

    if (MR::isOnLuigiHiding()) {
        _38->appear();
    }
#ifdef TARGET_PC
    if (PauseMenuExtraButtons* pExtra = getExtra(this)) {
        pExtra->appearButtons();
    }
#endif

    setNerve(GET_NERVE(PauseMenu, PauseMenuNrvSelecting));
    LayoutActor::appear();

    const char* pCoinPanePos = "CPosition1";
    const char* pPiecePanePos = "PPosition1";

    if (coinNum >= 100) {
        pCoinPanePos = "CPosition3";
    } else if (coinNum >= 10) {
        pCoinPanePos = "CPosition2";
    }

    if (starPieceNum >= 1000) {
        pPiecePanePos = "PPosition4";
    } else if (starPieceNum >= 100) {
        pPiecePanePos = "PPosition3";
    } else if (starPieceNum >= 10) {
        pPiecePanePos = "PPosition2";
    }

    MR::copyPaneTrans(&mCoinNumPos, this, pCoinPanePos);
    MR::copyPaneTrans(&mStarPieceNumPos, this, pPiecePanePos);
}

void PauseMenu::draw() const {
    LayoutActor::draw();
#ifdef TARGET_PC
    if (PauseMenuExtraButtons* pExtra = getExtra(this)) {
        if (!MR::isDead(pExtra)) {
            pExtra->draw();
        }
    }
#endif

    if (mLuigiLetter != nullptr) {
        mLuigiLetter->draw();
    }
}

void PauseMenu::kill() {
    LayoutActor::kill();
#ifdef TARGET_PC
    if (PauseMenuExtraButtons* pExtra = getExtra(this)) {
        pExtra->kill();
    }
    port_vr_pause_menu(0);
#endif

    if (_54) {
        MR::activateDefaultGameLayout();
    }
}

void PauseMenu::control() {
    _20->update();

    if (_24 != nullptr) {
        _24->update();
    } else {
        _28.x = 0.0f;
        _28.y = 50.0f;
    }

    if (_38 != nullptr) {
        _38->update();
    }

    mStageTitleOffset.y = 39.0f;
#ifdef TARGET_PC
    // Report pause-menu selecting state so mobile hides virtual controls and uses direct tap.
    port_vr_pause_menu(isNerve(GET_NERVE(PauseMenu, PauseMenuNrvSelecting)));
#endif
}

void PauseMenu::updateStarPane() {
    GalaxyStatusAccessor accessor = MR::makeCurrentGalaxyStatusAccessor();
    const char* starPaneNames[7] = {"ShaStarA", "ShaStarB", "ShaStarC", "ShaStarD", "ShaStarE", "ShaStarF", "ShaStarG"};
    const char* starPicPaneNames[7] = {"PicStarA", "PicStarB", "PicStarC", "PicStarD", "PicStarE", "PicStarF", "PicStarG"};

    for (s32 i = 0; i < ARRAY_SIZEU(starPaneNames); i++) {
        MR::hidePaneRecursive(this, starPaneNames[i]);
    }

    if (::isStageHideScenarioTitle()) {
        return;
    }

    s32 extraStarCount = 0;
    bool isInvalidAstroDome = !MR::isOnGameEventFlagUseAstroDome();

    for (s32 i = 0; i < ARRAY_SIZEU(starPaneNames); i++) {
        if (i < accessor.getPowerStarNum()) {
            if (MR::hasPowerStarInCurrentStage(i + 1)) {
                if (i < accessor.getNormalScenarioNum()) {
                    MR::showPaneRecursive(this, starPaneNames[i]);
                } else {
                    MR::showPaneRecursive(this, starPaneNames[accessor.getNormalScenarioNum() + extraStarCount]);
                    extraStarCount++;
                }
            } else if (i < accessor.getNormalScenarioNum()) {
                MR::showPaneRecursive(this, starPaneNames[i]);
                MR::hidePaneRecursive(this, starPicPaneNames[i]);
            }
        }

        if (isInvalidAstroDome) {
            break;
        }
    }

    MR::startPaneAnim(this, "Stars", "Star", 1);

    f32 frame = isInvalidAstroDome ? 0.0f : accessor.getNormalScenarioNum() + extraStarCount - 1;
    MR::setPaneAnimFrameAndStop(this, "Stars", frame, 1);
}

void PauseMenu::startPaneAnimWithoutButton(const char* pAnimName) {
    MR::startPaneAnim(this, "BG", pAnimName, 0);
    MR::startPaneAnim(this, "PicStagebase", pAnimName, 0);
    MR::startPaneAnim(this, "PicStagebase1", pAnimName, 0);
    MR::startPaneAnim(this, "Stars", pAnimName, 0);
    MR::startPaneAnim(this, "Counter", pAnimName, 0);
}

bool PauseMenu::isPaneAnimStoppedWithoutButton() const {
    return MR::isPaneAnimStopped(this, "BG", 0) && MR::isPaneAnimStopped(this, "PicStagebase", 0) &&
           MR::isPaneAnimStopped(this, "PicStagebase1", 0) && MR::isPaneAnimStopped(this, "Stars", 0) && MR::isPaneAnimStopped(this, "Counter", 0);
}

void PauseMenu::forceToWaitAllButton() {
    _20->forceToWait();

    if (_24 != nullptr) {
        _24->forceToWait();
    }

    bool b = _38 == nullptr || _38->isHidden();

    if (!b) {
        _38->forceToWait();
    }
#ifdef TARGET_PC
    if (PauseMenuExtraButtons* pExtra = getExtra(this)) {
        pExtra->forceToWait();
    }
#endif
}

void PauseMenu::exeSelecting() {
#ifdef TARGET_PC
    if (port_is_settings_open()) {
        return;
    }
    PauseMenuExtraButtons* pExtra = getExtra(this);
#endif
    bool isPointingTrigger = _20->isPointingTrigger() || (_24 != nullptr && _24->isPointingTrigger()) ||
                             (!(_38 == nullptr || _38->isHidden()) && _38->isPointingTrigger())
#ifdef TARGET_PC
                             || (pExtra != nullptr && pExtra->isPointingTrigger())
#endif
                             ;

    if (isPointingTrigger) {
        MR::startSystemSE("SE_SY_SELECT_PAUSE_ITEM", -1, -1);
    }

    bool isLetterHidden;

    if (_20->trySelect() || (_24 != nullptr && _24->trySelect()) || (!(isLetterHidden = (_38 == nullptr || _38->isHidden())) && _38->trySelect())
#ifdef TARGET_PC
        || (pExtra != nullptr && pExtra->trySelect())
#endif
    ) {
        setNerve(GET_NERVE(PauseMenu, PauseMenuNrvDecided));
        return;
    }

    bool isAnimStopped = isPaneAnimStoppedWithoutButton() && !_20->isAppearing() && (_24 == nullptr || !_24->isAppearing()) &&
                         ((_38 == nullptr || _38->isHidden()) || !_38->isAppearing())
#ifdef TARGET_PC
                         && (pExtra == nullptr || !pExtra->isAppearing())
#endif
                         ;

    if (isAnimStopped && (MR::testCorePadTriggerPlus(0) || MR::testCorePadTriggerMinus(0)
#ifdef TARGET_PC
                          || port_input_take_unpause_request()
#endif
                          )) {
        MR::startSystemSE("SE_SY_PAUSE_OFF", -1, -1);
        MR::startCSSound("CS_CLICK_CLOSE", nullptr, 0);
        setNerve(GET_NERVE(PauseMenu, PauseMenuNrvDisappear));
    }
}

void PauseMenu::exeDecided() {
    if (_20->mIsSelected) {
        if (_20->isTimingForSelectedSe()) {
            MR::startSystemSE("SE_SY_PAUSE_OFF", -1, -1);
            MR::startCSSound("CS_CLICK_CLOSE", nullptr, 0);
        }

        if (_20->isDecidedWait()) {
            setNerve(GET_NERVE(PauseMenu, PauseMenuNrvDisappear));
        }
    } else if (_24 != nullptr && _24->mIsSelected) {
        if (_24->isTimingForSelectedSe()) {
            MR::startSystemSE("SE_SY_PAUSE_OFF", -1, -1);
            MR::startCSSound("CS_CLICK_CLOSE", nullptr, 0);
        }

        if (_24->isDecidedWait()) {
            if (::isInvalidBackAstroDome()) {
                setNerve(GET_NERVE(PauseMenu, PauseMenuNrvGameDataSave));
            } else {
                setNerve(GET_NERVE(PauseMenu, PauseMenuNrvConfirm));
            }
        }
    } else {
        bool isLetterHidden = _38 == nullptr || _38->isHidden();

        if (!isLetterHidden && _38->mIsSelected) {
            if (_38->isTimingForSelectedSe()) {
                MR::startSystemSE("SE_SY_FILE_SEL_UPPER_DECIDE", -1, -1);
                MR::startCSSound("CS_CLICK_CLOSE", nullptr, 0);
            }

            if (_38->isDecidedWait()) {
                setNerve(GET_NERVE(PauseMenu, PauseMenuNrvLuigiLetter));
            }
        }
#ifdef TARGET_PC
        else if (PauseMenuExtraButtons* pExtra = getExtra(this)) {
            if (pExtra->isSelected()) {
                if (pExtra->isTimingForSelectedSe()) {
                    MR::startSystemSE("SE_SY_DECIDE_1P", -1, -1);
                    MR::startCSSound("CS_CLICK_CLOSE", nullptr, 0);
                }
                if (pExtra->isDecidedWait()) {
                    port_open_settings_from_pause(pExtra->selectedAction());
                    forceToWaitAllButton();
                    setNerve(GET_NERVE(PauseMenu, PauseMenuNrvSelecting));
                }
            }
        }
#endif
    }
}

void PauseMenu::exeDisappear() {
    if (MR::isFirstStep(this)) {
#ifdef TARGET_PC
        port_input_discard_unpause_request();
#endif
        startPaneAnimWithoutButton("End");
        _20->disappear();

        if (_24 != nullptr) {
            _24->disappear();
        }

        bool b = _38 == nullptr || _38->isHidden();

        if (!b) {
            _38->disappear();
        }
#ifdef TARGET_PC
        if (PauseMenuExtraButtons* pExtra = getExtra(this)) {
            pExtra->disappearButtons();
        }
#endif
    }

    if (isPaneAnimStoppedWithoutButton() && _20->isHidden() && (_24 == nullptr || _24->isHidden())) {
        bool b = _38 == nullptr || _38->isHidden();
#ifdef TARGET_PC
        PauseMenuExtraButtons* pExtra = getExtra(this);
        b = b && (pExtra == nullptr || pExtra->isHidden());
#endif

        if (b) {
            kill();
        }
    }
}

void PauseMenu::exeConfirm() {
    if (MR::isFirstStep(this)) {
        const char* pMessageId = ::isInvalidBackAstroDome() ? "PauseMenu_ConfirmEndGame" : "PauseMenu_ConfirmBackAstroDome";

        _30->appear(pMessageId, SysInfoWindow::Type_YesNo, SysInfoWindow::TextPos_Center, SysInfoWindow::MessageType_System);
    }

    if (MR::isDead(_30)) {
        if (_30->isSelectedYes()) {
            MR::closeSystemWipeFadeWithCaptureScreen(::cBackSequenceFadeFrame);

            if (::isInvalidBackAstroDome()) {
                MR::requestChangeSceneTitle();
            } else {
                MR::requestChangeStageGoBackAstroDome();
            }
        } else {
            forceToWaitAllButton();
            setNerve(GET_NERVE(PauseMenu, PauseMenuNrvSelecting));
        }
    }
}

void PauseMenu::exeGameDataSave() {
    if (MR::isFirstStep(this)) {
        GameSequenceFunction::startGameDataSaveSequence(false, true);
    }

    if (GameSequenceFunction::isActiveSaveDataHandleSequence()) {
        return;
    }

    if (GameSequenceFunction::isSuccessSaveDataHandleSequence()) {
        setNerve(GET_NERVE(PauseMenu, PauseMenuNrvConfirm));
    } else {
        forceToWaitAllButton();
        setNerve(GET_NERVE(PauseMenu, PauseMenuNrvSelecting));
    }
}

void PauseMenu::exeLuigiLetter() {
    if (MR::isFirstStep(this)) {
        mLuigiLetter->appear();
    }

    if (MR::isDead(mLuigiLetter)) {
        forceToWaitAllButton();
        setNerve(GET_NERVE(PauseMenu, PauseMenuNrvSelecting));
    }
}
