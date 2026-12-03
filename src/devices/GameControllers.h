#pragma once

#include "DeviceRoots.h"
#include "lang/Value.h"

#include <string>
#include <vector>

class GameControllers {
public:
    GameControllers();
    ~GameControllers();

    GameControllers(const GameControllers&) = delete;
    GameControllers& operator=(const GameControllers&) = delete;

    bool dryRun = false;

    static const std::vector<DeviceRootName>& rootNames();

    bool handles(const std::string& root);
    Value get(const std::string& root, const std::string& rest);
    void set(const std::string& root, const std::string& rest, const Value& value);
    void poll();
    void reset();
    void pokeWiimote(int index, int address, int value);
    void sendWiimote(int index, int report, const std::vector<int>& bytes);

    // Hardware-free state injection for tests. It writes the same fields the
    // polling code fills, so Any mappings can be exercised without a device.
    struct XInputInjection {
        bool connected = false;
        unsigned short buttons = 0;
        unsigned char leftTrigger = 0;
        unsigned char rightTrigger = 0;
        short leftX = 0;
        short leftY = 0;
        short rightX = 0;
        short rightY = 0;
    };

    struct NunchukInjection {
        bool connected = false;
        double x = 0;
        double y = 0;
        bool c = false;
        bool z = false;
    };

    struct ClassicInjection {
        bool connected = false;
        bool a = false;
        bool b = false;
        bool x = false;
        bool y = false;
        bool up = false;
        bool down = false;
        bool left = false;
        bool right = false;
        bool plus = false;
        bool minus = false;
        bool home = false;
        bool l = false;
        bool r = false;
        bool zl = false;
        bool zr = false;
        double leftX = 0;
        double leftY = 0;
        double rightX = 0;
        double rightY = 0;
    };

    void injectXInput(int index, const XInputInjection& state);
    void injectNunchuk(int index, const NunchukInjection& state);
    void injectClassic(int index, const ClassicInjection& state);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};
