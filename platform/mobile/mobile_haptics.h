#pragma once

#include <jni.h>

namespace mobile_haptics {

enum class HapticType {
    Click,       // Short tactile click for virtual buttons (A, B, Z, D-pad)
    Tick,        // Light micro-tick for UI controls, slider adjustments, tab switches
    Spin,        // Energetic pulse for Mario spin attacks & Launch Stars
    RumblePulse  // Engine rumble motor engagement
};

struct VibDevice {
    int id = 0;
    char name[64] = {};
};

void init(JavaVM* vm, jobject activity);
void shutdown();
void setLastGamepadDeviceId(int devId);
void refreshDevices();
int getDevices(VibDevice* out, int maxCount);
void getActiveDeviceLabel(int targetId, const char* targetName, char* out, int outSz);
void trigger(HapticType type);
void triggerTest();
void cancel();
void updateRumble(int rumbleActive);

} // namespace mobile_haptics
