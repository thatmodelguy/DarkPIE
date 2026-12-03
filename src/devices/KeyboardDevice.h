#pragma once

#include "lang/Value.h"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class KeyboardDevice {
public:
    KeyboardDevice();
    ~KeyboardDevice();

    bool dryRun = false;

    Value get(const std::string& keyName);
    void poll();
    void setHeld(const std::string& keyName, bool down);
    void setProperty(const std::string& name, const Value& value);
    void press(const std::string& keyName);
    void release(const std::string& keyName);
    void releaseAllHeld();
    void typeText(const std::string& text);
    void swallow(const std::string& keyName, bool on);
    bool isSwallowedVk(unsigned long vk) const;
    void endFrame();
    void reset();

    static std::string canonicalize(std::string name);
    static bool isKnownKey(const std::string& name);
    // Documented Keyboard fields such as Count, RawInput and RepeatRate are
    // properties, not key names. The script checker must not reject them as
    // misspelled keys.
    enum class PropertyAccess { Unknown, Writable, ReadOnly };
    static PropertyAccess propertyAccess(const std::string& name);

    const std::unordered_set<std::string>& heldThisFrame() const { return desiredHeld_; }

    // Called by the raw-input window procedure for keyboard events.
    void handleRaw(void* headerDevice, unsigned short vk, unsigned short scan, unsigned short flags);

private:
    unsigned short vkFor(const std::string& name) const;
    bool isModifierKeyName(const std::string& key) const;
    void sendVk(unsigned short vk, bool down);
    void sendNamed(const std::string& key, bool down);
    void sendUnicode(wchar_t ch, bool down);
    int keyboardCount() const;
    bool anyKeyDown() const;
    void installSwallowHook();
    void removeSwallowHook();
    void ensureRawInput();
    void pumpRawInput();
    void injectScanCode(unsigned short scan);
    void injectVirtualKey(unsigned short vk);
    unsigned short currentVk(unsigned short& scan) const;
    int rowForVk(unsigned short vk) const;
    static double systemRepeatRateHz();

    std::unordered_map<std::string, unsigned short> map_;
    std::unordered_set<std::string> desiredHeld_;
    std::unordered_set<std::string> physicallyHeld_;
    std::unordered_set<unsigned short> swallowedVk_;
    std::vector<std::pair<unsigned short, bool>> taps_;
    bool repeatFakeKeys_ = true;
    // GlovePIE's RepeatMultipleFakeKeys=false enables repeats for every held
    // key; true keeps the normal keyboard behaviour of repeating only the
    // most recently pressed key.
    bool repeatMultipleFakeKeys_ = true;
    double repeatRateHz_ = 0;
    double repeatDelaySec_ = 0.4;
    std::unordered_map<std::string, long long> repeatNextMs_;
    std::string lastPressedKey_;
    bool rawInput_ = false;
    bool rawReady_ = false;
    void* hwnd_ = nullptr;
    std::unordered_set<unsigned short> rawHeldVk_;
    unsigned short rawLastVk_ = 0;
    unsigned short rawLastScan_ = 0;
    void* swallowHook_ = nullptr;
};
