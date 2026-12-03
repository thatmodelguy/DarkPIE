#include <Windows.h>
#include <xinput.h>

#include "devices/DeviceBus.h"
#include "devices/GameControllers.h"
#include "devices/KeyboardDevice.h"
#include "devices/MouseDevice.h"
#include "devices/SpeechDevice.h"
#include "lang/Builtins.h"
#include "lang/Lexer.h"
#include "lang/Parser.h"
#include "lang/ScriptCheck.h"
#include "lang/Vm.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

static int g_failed = 0;

static void check(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++g_failed;
    } else {
        std::cout << "ok: " << msg << "\n";
    }
}

static Program parse(const std::string& src) {
    Lexer lexer(src);
    Parser parser(lexer.tokenize());
    return parser.parse();
}

static Program parseAll(const std::string& src) {
    Lexer lexer(src);
    Parser parser(lexer.tokenize());
    return parser.parseAll();
}

int main() {
    {
        auto tokens = Lexer("// hi\nKey.Enter = said(\"jump\")\n").tokenize();
        bool sawSaid = false;
        bool sawString = false;
        for (const auto& t : tokens) {
            if (t.kind == TokenKind::Identifier && t.text == "said") sawSaid = true;
            if (t.kind == TokenKind::String && t.text == "jump") sawString = true;
        }
        check(sawSaid && sawString, "lexer said() and string");
    }
    {
        auto tokens = Lexer("' comment\n% also\nREM basic\nEnter = true\n").tokenize();
        bool sawEnter = false;
        for (const auto& t : tokens)
            if (t.kind == TokenKind::Identifier && t.text == "enter") sawEnter = true;
        check(sawEnter, "lexer skips ', %, REM comments");
    }
    {
        Program p = parse("Key.Enter = said(\"jump\")\n");
        check(p.error.empty(), "parse assignment said()");
        check(p.statements.size() == 1, "one statement");
        auto* as = dynamic_cast<AssignStmt*>(p.statements[0].get());
        check(as != nullptr, "is assignment");
        auto* call = as ? dynamic_cast<CallExpr*>(as->value.get()) : nullptr;
        check(call && call->name == "said", "rhs is said()");
    }
    {
        Program p = parse("Enter = said(\"jump\")\n");
        check(p.error.empty(), "bare key assignment");
    }
    {
        Program p = parse("if said(\"open notepad\", 5) then\n  Press(Key.LeftWindows)\n  wait 100 ms\n  Type(\"notepad\")\nend if\n");
        check(p.error.empty(), "parse if/then/wait/press/type");
        auto* ifs = dynamic_cast<IfStmt*>(p.statements[0].get());
        check(ifs && ifs->thenBody.size() == 3, "if body has 3 statements");
    }
    {
        Program p = parse("Key.F1 = said(\"fire\", 2) or said(\"shoot\", 2)\n");
        check(p.error.empty(), "parse or of said()");
        auto* asOr = dynamic_cast<AssignStmt*>(p.statements.empty() ? nullptr : p.statements[0].get());
        check(asOr != nullptr, "or-of-said is an assignment");
    }
    {
        Program p = parse("debug = microphone.CompletePhrase\nsay(\"Ready\")\n");
        check(p.error.empty(), "parse debug and say");
    }
    {
        Program p = parse("said(\"hello\") => Key.Space\n");
        check(p.error.empty(), "parse reverse arrow assignment");
        auto* as = dynamic_cast<AssignStmt*>(p.statements[0].get());
        check(as && as->op == AssignOp::Arrow, "arrow op");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.keyboard().dryRun = true;
        Vm vm;
        vm.load(parse("Key.Enter = said(\"jump\")\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(!bus.keyboard().heldThisFrame().count("enter"), "enter not held before speech");
        bus.speech().injectRecognition("jump", 0, false);
        bus.beginFrame();
        // beginFrame poll() clears inject — inject AFTER poll
        bus.speech().injectRecognition("jump", 0, false);
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("enter") == 1, "enter held after said jump");

        auto phrases = vm.collectSaidPhrases();
        check(phrases.size() == 1 && phrases[0] == "jump", "collect said phrases");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.keyboard().dryRun = true;
        Vm vm;
        vm.load(parse("var.x = 3\ndebug = var.x\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.getVar("x").asNumber() == 3, "var assignment");
        check(bus.consumeDebug() == "3", "debug output");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        vm.load(parse("p5.A = true\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(!bus.warnings().empty(), "unsupported device warning");
    }
    {
        Program p = parse("midi.BassDrum1 = true\n"
                          "midi.C5 = space\n"
                          "midi.MiddleC = Key.Space\n"
                          "midi.Volume = 50%\n"
                          "midi.Channel4.Instrument = 1\n"
                          "midi.FSharp8 = Enter\n"
                          "if pressed(Space) then midi.C5Velocity = 80%\n"
                          "debug = 25% of 8\n");
        if (!p.error.empty()) std::cerr << "midi parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse MIDI note/volume/percent script");
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        Program run = parse("midi.BassDrum1 = true\n"
                            "midi.Volume = 50%\n"
                            "midi.Instrument = 5\n"
                            "debug = 25% of 8\n");
        if (!run.error.empty()) std::cerr << "midi run parse: " << run.error << "\n";
        vm.load(std::move(run));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.warnings().empty(), "midi is a supported device");
        check(bus.get("midi.volume").asNumber() > 0.49 && bus.get("midi.volume").asNumber() < 0.51,
              "midi.Volume 50% is 0.5");
        check(bus.get("midi.instrument").asNumber() == 5, "midi.Instrument stores 5");
        check(bus.get("debug").asNumber() == 2, "25% of 8 is 2");
        check(bus.get("midi.firstnote").asNumber() == -1, "midi.FirstNote is -1 with no input");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        vm.load(parse("wiimote.A = true\n"
                      "PPJoy.Analog0 = 0.5\n"
                      "debug = joystick.x\n"
                      "Key.Enter = XInput.A or Any.Cross\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.warnings().empty(), "controller devices do not warn");
        check(bus.get("wiimote.A").isTruthy(), "wiimote.A can be set without hardware");
        check(bus.get("ppjoy.analog0").asNumber() == 0.5, "PPJoy analog0 stores value");
        Program p = parse("if joystick.Button1 then\n  mouse.LeftButton = true\nendif\n"
                          "debug = wiimote.Pitch\n"
                          "debug = XInput1.Joy1X\n"
                          "Any.Vibration1 = 0.2\n");
        if (!p.error.empty()) std::cerr << "controller parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse joystick/wiimote/xinput/any script");
    }
    {
        Program p = parse("debug = Any.Joy1X\n"
                          "debug = Any.Joy1Y\n"
                          "debug = Any.Joy2X\n"
                          "debug = Any.Joy2Y\n"
                          "debug = Any.DPadLeft\n"
                          "debug = Any.DPadRight\n"
                          "debug = Any.DPadUp\n"
                          "debug = Any.DPadDown\n"
                          "debug = Any.Left\n"
                          "debug = Any.Right\n"
                          "debug = Any.Up\n"
                          "debug = Any.Down\n"
                          "debug = Any.LeftThumbLeft\n"
                          "debug = Any.LeftThumbRight\n"
                          "debug = Any.LeftThumbUp\n"
                          "debug = Any.LeftThumbDown\n"
                          "debug = Any.RightThumbLeft\n"
                          "debug = Any.RightThumbRight\n"
                          "debug = Any.RightThumbUp\n"
                          "debug = Any.RightThumbDown\n"
                          "debug = Any.Joy1Run\n"
                          "debug = Any.Joy2Run\n"
                          "debug = Any.L3\n"
                          "debug = Any.R3\n"
                          "debug = Any.LeftTrigger\n"
                          "debug = Any.RightTrigger\n"
                          "debug = Any.L1\n"
                          "debug = Any.L2\n"
                          "debug = Any.R1\n"
                          "debug = Any.R2\n"
                          "debug = Any.Select\n"
                          "debug = Any.Start\n"
                          "debug = Any.Home\n"
                          "debug = Any.Triangle\n"
                          "debug = Any.Circle\n"
                          "debug = Any.Cross\n"
                          "debug = Any.Square\n"
                          "debug = Any.RightThumbButton1\n"
                          "debug = Any.RightThumbButton2\n"
                          "debug = Any.RightThumbButton3\n"
                          "debug = Any.RightThumbButton4\n"
                          "debug = Any.RightThumbButton5\n"
                          "debug = Any.RightThumbButton6\n"
                          "debug = Any.LeftThumbButton1\n"
                          "debug = Any.LeftThumbButton2\n"
                          "debug = Any.LeftThumbButton3\n");
        if (!p.error.empty()) std::cerr << "any fields parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse documented Any controller fields");
    }
    {
        GameControllers controllers;
        controllers.dryRun = true;
        GameControllers::XInputInjection pad;
        pad.connected = true;
        pad.buttons = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_Y |
                      XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_LEFT_SHOULDER |
                      XINPUT_GAMEPAD_RIGHT_SHOULDER;
        pad.leftTrigger = 200;
        pad.rightTrigger = 200;
        pad.leftX = -30000;
        pad.leftY = 30000;
        pad.rightX = 30000;
        pad.rightY = -30000;
        controllers.injectXInput(1, pad);
        check(controllers.get("XInput", "Joy1Y").asNumber() < -0.9,
              "XInput Joy1Y is negative when the left stick is up");
        check(controllers.get("XInput", "Joy2Y").asNumber() > 0.9,
              "XInput Joy2Y is positive when the right stick is down");
        check(controllers.get("Any", "A").isTruthy(), "Any.A maps XInput A");
        check(controllers.get("Any", "B").isTruthy(), "Any.B maps XInput B");
        check(controllers.get("Any", "X").isTruthy(), "Any.X maps XInput X");
        check(controllers.get("Any", "Y").isTruthy(), "Any.Y maps XInput Y");
        check(controllers.get("Any", "Start").isTruthy(), "Any.Start maps XInput Start");
        check(controllers.get("Any", "Select").isTruthy(), "Any.Select maps XInput Back");
        check(controllers.get("Any", "L1").isTruthy(), "Any.L1 maps XInput LeftShoulder");
        check(controllers.get("Any", "R1").isTruthy(), "Any.R1 maps XInput RightShoulder");
        check(controllers.get("Any", "LeftTrigger").asNumber() > 0.7, "Any.LeftTrigger maps XInput trigger");
        check(controllers.get("Any", "RightTrigger").asNumber() > 0.7, "Any.RightTrigger maps XInput trigger");
        check(controllers.get("Any", "L2").asNumber() > 0.7, "Any.L2 maps XInput trigger");
        check(controllers.get("Any", "R2").isTruthy(), "Any.R2 maps XInput RightShoulder");
        check(controllers.get("Any", "LeftThumbLeft").isTruthy(), "Any.LeftThumbLeft maps XInput left stick");
        check(controllers.get("Any", "LeftThumbUp").isTruthy(), "Any.LeftThumbUp maps XInput left stick");
        check(controllers.get("Any", "RightThumbRight").isTruthy(), "Any.RightThumbRight maps XInput right stick");
        check(controllers.get("Any", "RightThumbDown").isTruthy(), "Any.RightThumbDown maps XInput right stick");
        check(controllers.get("Any", "Joy1Run").isTruthy(), "Any.Joy1Run maps XInput left stick");
        check(controllers.get("Any", "Joy2Run").isTruthy(), "Any.Joy2Run maps XInput right stick");

        pad.buttons = XINPUT_GAMEPAD_LEFT_THUMB;
        controllers.injectXInput(1, pad);
        check(controllers.get("Any", "L3").isTruthy(), "Any.L3 maps XInput LeftThumb");
        check(!controllers.get("Any", "R3").isTruthy(), "Any.R3 is clear without XInput RightThumb");
        pad.buttons = XINPUT_GAMEPAD_RIGHT_THUMB;
        controllers.injectXInput(1, pad);
        check(!controllers.get("Any", "L3").isTruthy(), "Any.L3 is clear without XInput LeftThumb");
        check(controllers.get("Any", "R3").isTruthy(), "Any.R3 maps XInput RightThumb");
    }
    {
        GameControllers controllers;
        controllers.dryRun = true;
        GameControllers::NunchukInjection nunchuk;
        nunchuk.connected = true;
        nunchuk.x = 1.0;
        nunchuk.y = -1.0;
        nunchuk.c = true;
        nunchuk.z = true;
        controllers.injectNunchuk(1, nunchuk);
        check(controllers.get("Any", "Right").isTruthy(), "Any.Right maps Nunchuk stick");
        check(controllers.get("Any", "Up").isTruthy(), "Any.Up maps Nunchuk stick");
        check(controllers.get("Any", "LeftThumbRight").isTruthy(), "Any.LeftThumbRight maps Nunchuk");
        check(controllers.get("Any", "LeftThumbUp").isTruthy(), "Any.LeftThumbUp maps Nunchuk");
        check(controllers.get("Any", "Joy1Run").isTruthy(), "Any.Joy1Run maps Nunchuk stick");
        check(controllers.get("Any", "L1").isTruthy(), "Any.L1 maps Nunchuk C");
        check(controllers.get("Any", "LeftTrigger").isTruthy(), "Any.LeftTrigger maps Nunchuk Z");
        check(controllers.get("Any", "L2").isTruthy(), "Any.L2 maps Nunchuk Z");
        check(!controllers.get("Any", "RightThumbRight").isTruthy(), "Nunchuk has no right thumb");
        check(!controllers.get("Any", "Joy2Run").isTruthy(), "Nunchuk has no second run stick");
    }
    {
        GameControllers controllers;
        controllers.dryRun = true;
        GameControllers::ClassicInjection classic;
        auto classicButton = [&](bool GameControllers::ClassicInjection::*field) {
            classic = {};
            classic.connected = true;
            classic.*field = true;
            controllers.injectClassic(1, classic);
        };
        classicButton(&GameControllers::ClassicInjection::b);
        check(controllers.get("Any", "A").isTruthy(), "Any.A maps Classic B");
        check(!controllers.get("Any", "B").isTruthy(), "Classic B does not map Any.B");
        classicButton(&GameControllers::ClassicInjection::a);
        check(controllers.get("Any", "B").isTruthy(), "Any.B maps Classic A");
        check(!controllers.get("Any", "A").isTruthy(), "Classic A does not map Any.A");
        classicButton(&GameControllers::ClassicInjection::y);
        check(controllers.get("Any", "X").isTruthy(), "Any.X maps Classic Y");
        check(!controllers.get("Any", "Y").isTruthy(), "Classic Y does not map Any.Y");
        classicButton(&GameControllers::ClassicInjection::x);
        check(controllers.get("Any", "Y").isTruthy(), "Any.Y maps Classic X");
        check(!controllers.get("Any", "X").isTruthy(), "Classic X does not map Any.X");
        classicButton(&GameControllers::ClassicInjection::plus);
        check(controllers.get("Any", "Start").isTruthy(), "Any.Start maps Classic Plus");
        check(!controllers.get("Any", "Select").isTruthy(), "Classic Plus does not map Select");
        classicButton(&GameControllers::ClassicInjection::minus);
        check(controllers.get("Any", "Select").isTruthy(), "Any.Select maps Classic Minus");
        check(!controllers.get("Any", "Start").isTruthy(), "Classic Minus does not map Start");
        classicButton(&GameControllers::ClassicInjection::home);
        check(controllers.get("Any", "Home").isTruthy(), "Any.Home maps Classic Home");
        classicButton(&GameControllers::ClassicInjection::zl);
        check(controllers.get("Any", "L1").isTruthy(), "Any.L1 maps Classic ZL");
        classicButton(&GameControllers::ClassicInjection::zr);
        check(controllers.get("Any", "R1").isTruthy(), "Any.R1 maps Classic ZR");
        classicButton(&GameControllers::ClassicInjection::l);
        check(controllers.get("Any", "LeftTrigger").isTruthy(), "Any.LeftTrigger maps Classic L");
        check(controllers.get("Any", "L2").isTruthy(), "Any.L2 maps Classic L");
        classicButton(&GameControllers::ClassicInjection::r);
        check(controllers.get("Any", "RightTrigger").isTruthy(), "Any.RightTrigger maps Classic R");
        classicButton(&GameControllers::ClassicInjection::up);
        check(controllers.get("Any", "DPadUp").isTruthy(), "Any.DPadUp maps Classic Up");
        check(!controllers.get("Any", "DPadDown").isTruthy(), "Classic Up does not map DPadDown");
        classicButton(&GameControllers::ClassicInjection::down);
        check(controllers.get("Any", "DPadDown").isTruthy(), "Any.DPadDown maps Classic Down");
        classicButton(&GameControllers::ClassicInjection::left);
        check(controllers.get("Any", "DPadLeft").isTruthy(), "Any.DPadLeft maps Classic Left");
        classicButton(&GameControllers::ClassicInjection::right);
        check(controllers.get("Any", "DPadRight").isTruthy(), "Any.DPadRight maps Classic Right");

        classic = {};
        classic.connected = true;
        classic.leftX = 1.0;
        classic.leftY = -1.0;
        classic.rightX = -1.0;
        classic.rightY = 1.0;
        controllers.injectClassic(1, classic);
        check(controllers.get("Any", "Right").isTruthy(), "Any.Right maps Classic left stick");
        check(controllers.get("Any", "Up").isTruthy(), "Any.Up maps Classic left stick");
        check(controllers.get("Any", "LeftThumbRight").isTruthy(), "Any.LeftThumbRight maps Classic left stick");
        check(controllers.get("Any", "LeftThumbUp").isTruthy(), "Any.LeftThumbUp maps Classic left stick");
        check(controllers.get("Any", "Joy1Run").isTruthy(), "Any.Joy1Run maps Classic left stick");
        check(controllers.get("Any", "RightThumbLeft").isTruthy(), "Any.RightThumbLeft maps Classic right stick");
        check(controllers.get("Any", "RightThumbDown").isTruthy(), "Any.RightThumbDown maps Classic right stick");
        check(controllers.get("Any", "Joy2Run").isTruthy(), "Any.Joy2Run maps Classic right stick");
        check(!controllers.get("Any", "L3").isTruthy(), "Classic has no L3");
        check(!controllers.get("Any", "R3").isTruthy(), "Classic has no R3");
    }
    {
        Program p = parse("if starting then var.Control = 1\n"
                          "W = XInput1.Joy1Y > 0.2\n"
                          "S = XInput1.Joy1Y < -0.2\n"
                          "A = XInput1.Joy1X < -0.2\n"
                          "D = XInput1.Joy1X > 0.2\n"
                          "Mouse.DirectInputX = Mouse.DirectInputX + 15*deadzone(XInput1.Joy2X)\n"
                          "Mouse.DirectInputY = Mouse.DirectInputY - 15*deadzone(XInput1.Joy2Y)\n"
                          "key.1 = XInput1.Up\n"
                          "key.2 = XInput1.Down\n"
                          "KEY.space = XInput1.A\n"
                          "key.c = XInput1.B\n"
                          "R = XInput1.X\n"
                          "key.e= XInput1.Y\n"
                          "key.r  = XInput1.RightShoulder\n"
                          "key.shift = XInput1.LeftShoulder\n"
                          "Mouse.LeftButton = XInput1.RightTrigger\n"
                          "Mouse.RightButton = XInput1.LeftTrigger\n"
                          "Escape = XInput1.Start\n"
                          "if XInput1.RightTrigger then\n"
                          "   if PPJoy1.Digital0 then\n"
                          "      XInput1.Vibration1 = 1\n"
                          "   else\n"
                          "      XInput1.Vibration2 = 1\n"
                          "   end\n"
                          "   wait 1 s\n"
                          "   if PPJoy1.Digital0 then\n"
                          "      XInput1.Vibration1 = 0\n"
                          "   else\n"
                          "      XInput1.Vibration2 = 0\n"
                          "   end IF\n"
                          "end IF\n");
        if (!p.error.empty()) std::cerr << "guru xbox parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse Guru Xbox 360 script");
    }
    {
        Program p = parse("Wiimote.Led1 = true\n"
                          "if wiimote.PointerVisible but not var.PointerBump then\n"
                          "mouse.x = wiimote.PointerX\n"
                          "mouse.y = wiimote.PointerY\n"
                          "end if\n"
                          "mouse.LeftButton = Wiimote.A and KeepDown(Wiimote.PointerVisible,0.5s)\n"
                          "mouse.RightButton = Wiimote.B and KeepDown(Wiimote.PointerVisible,0.5s)\n"
                          "mouse.MiddleButton = Wiimote.One and KeepDown(Wiimote.PointerVisible,0.5s)\n"
                          "if wiimote.Plus then\n"
                          "mouse.WheelUp = true\n"
                          "wait 30ms\n"
                          "mouse.WheelUp = false\n"
                          "wait 30ms\n"
                          "end if\n"
                          "if wiimote.Minus then\n"
                          "mouse.WheelDown = true\n"
                          "wait 30ms\n"
                          "mouse.WheelDown = false\n"
                          "wait 30ms\n"
                          "end if\n"
                          "key.W = Wiimote.Nunchuk.JoyY < -0.4\n"
                          "key.S = Wiimote.Nunchuk.JoyY > 0.4\n"
                          "key.A = Wiimote.Nunchuk.JoyX < -0.4\n"
                          "key.D = Wiimote.Nunchuk.JoyX > 0.4\n"
                          "key.Space = wiimote.Nunchuk.Z\n"
                          "key.LeftControl = wiimote.Nunchuk.C\n"
                          "key.Tab = wiimote.Down\n"
                          "key.1 = wiimote.Left\n"
                          "key.2 = wiimote.Right\n"
                          "key.3 = wiimote.Up\n"
                          "key.LeftShift = wiimote.Two\n"
                          "key.Escape = wiimote.Home\n");
        if (!p.error.empty()) std::cerr << "wii pointer parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse Wiimote pointer/nunchuk script");
        DeviceBus bus;
        bus.dryRun = true;
        bus.keyboard().dryRun = true;
        bus.mouse().dryRun = true;
        Vm vm;
        vm.load(std::move(p));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.warnings().empty(), "wiimote pointer script has no unknown-device warnings");
        check(!bus.get("wiimote.pointervisible").isTruthy(), "pointer hidden without IR");
        check(bus.get("wiimote.nunchuk.joyx").asNumber() == 0, "nunchuk JoyX is 0 without hardware");
    }
    {
        MouseDevice mouse;
        mouse.dryRun = true;
        mouse.handleRaw(nullptr, 0, 0, RI_MOUSE_WHEEL, WHEEL_DELTA);
        check(mouse.get("wheelup").isTruthy(), "raw wheel up is readable");
        check(!mouse.get("wheeldown").isTruthy(), "raw wheel up does not signal down");
        check(!mouse.get("wheelleft").isTruthy(), "raw wheel up does not signal left");
        check(!mouse.get("wheelright").isTruthy(), "raw wheel up does not signal right");
        mouse.endFrame();
        check(!mouse.get("wheelup").isTruthy(), "wheel event lasts one frame");
        mouse.handleRaw(nullptr, 0, 0, RI_MOUSE_WHEEL, -WHEEL_DELTA);
        check(mouse.get("wheeldown").isTruthy(), "raw wheel down is readable");
        check(!mouse.get("wheelup").isTruthy(), "raw wheel down does not signal up");
        mouse.endFrame();
        check(!mouse.get("wheeldown").isTruthy(), "wheel down event lasts one frame");
        mouse.handleRaw(nullptr, 0, 0, RI_MOUSE_HWHEEL, -WHEEL_DELTA);
        check(mouse.get("wheelleft").isTruthy(), "raw wheel left is readable");
        check(!mouse.get("wheelright").isTruthy(), "raw wheel left does not signal right");
        mouse.endFrame();
        check(!mouse.get("wheelleft").isTruthy(), "horizontal wheel event lasts one frame");
        mouse.handleRaw(nullptr, 0, 0, RI_MOUSE_HWHEEL, WHEEL_DELTA);
        check(mouse.get("wheelright").isTruthy(), "raw wheel right is readable");
        check(!mouse.get("wheelleft").isTruthy(), "raw wheel right does not signal left");
        mouse.endFrame();
        check(!mouse.get("wheelright").isTruthy(), "wheel right event lasts one frame");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.keyboard().dryRun = true;
        Vm vm;
        vm.load(parse("Key.Space = KeepDown(true, 0.5s)\n"));
        auto t0 = std::chrono::steady_clock::now();
        vm.setNow(t0);
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("space") == 1, "KeepDown 0.5s true while held");
        vm.setNow(t0 + std::chrono::milliseconds(200));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("space") == 1, "KeepDown 0.5s still true after 200ms");
    }
    {
        auto tokens = Lexer("KeepDown(Microphone.Said(\"go up\"), .50)\n").tokenize();
        bool sawDotNum = false;
        for (const auto& t : tokens)
            if (t.kind == TokenKind::Number && t.number > 0.49 && t.number < 0.51) sawDotNum = true;
        check(sawDotNum, "lexer .50 as number");
    }
    {
        Program p = parse("Key.1 = KeepDown(Microphone.Said(\"1\"), .10)\nKey.9 = said(\"9\")\n");
        if (!p.error.empty()) std::cerr << "Key.N parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse Key.1 and Key.9");
        auto* as = p.statements.empty() ? nullptr : dynamic_cast<AssignStmt*>(p.statements[0].get());
        auto* mem = as ? dynamic_cast<MemberExpr*>(as->target.get()) : nullptr;
        check(mem && mem->name == "1", "Key.1 member name is 1 not 0.1");
        DeviceBus bus;
        bus.dryRun = true;
        bus.keyboard().dryRun = true;
        Vm vm;
        vm.load(std::move(p));
        bus.beginFrame();
        bus.speech().injectRecognition("one", 0, false);
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("1") == 1, "saying one holds Key.1");
    }
    {
        Program p = parse("if said(\"walk\")\nw=1\nendif\nif said(\"halt\")\nw=0\nendif\n");
        check(p.error.empty(), "endif does not eat the next if");
        check(p.statements.size() == 2, "two if statements after endif");
    }
    {
        Program p = parse("if said(\"add object\")\nshift=1\nend if\nend if\n"
                          "if said(\"release\")\nctrl=0\nend if\n"
                          "if KeepDown(said(\"scroll in\"),1)\nwait 0.20/var.rate\nend if\n");
        if (!p.error.empty()) std::cerr << "extra endif: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "extra end if is ignored like GlovePIE");
        check(p.statements.size() == 3, "extra end if does not drop later ifs");
    }
    {
        Program p = parse("Key.W = KeepDown(Microphone.Said(\"step foward\"), .50)\n"
                          "toggle(key.ctrl)=said(\"radio\")\n"
                          "mouse.leftbutton = KeepDown(Microphone.Said(\"fire\"), .10)\n"
                          "var.rate = 12 Hz\n"
                          "if KeepDown(Microphone.Said(\"scroll right\"),.50)\n"
                          "wait 0.20/var.rate\n"
                          "end if\n");
        if (!p.error.empty()) std::cerr << "parse err: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse KeepDown, Microphone.Said, toggle, mouse, Hz");
        Vm vm;
        vm.load(std::move(p));
        auto phrases = vm.collectSaidPhrases();
        bool hasFire = false, hasRadio = false, hasScroll = false;
        for (const auto& s : phrases) {
            if (s == "fire") hasFire = true;
            if (s == "radio") hasRadio = true;
            if (s == "scroll right") hasScroll = true;
        }
        check(hasFire && hasRadio && hasScroll, "collect phrases from Microphone.Said and said()");
    }
    {
        Vm vm;
        vm.load(parse("Key.A = said(\"alpha\") and askedfor(\" beta \") and say(\"not a phrase\")\n"));
        auto phrases = vm.collectSaidPhrases();
        check(phrases.size() == 2 && phrases[0] == "alpha" && phrases[1] == "beta",
              "speech aliases pre-register their phrases");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.keyboard().dryRun = true;
        Vm vm;
        vm.load(parse("Key.Space = KeepDown(said(\"jump\"), .50)\n"));
        auto t0 = std::chrono::steady_clock::now();
        vm.setNow(t0);
        bus.beginFrame();
        bus.speech().injectRecognition("jump", 0, false);
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("space") == 1, "KeepDown true on said pulse");
        vm.setNow(t0 + std::chrono::milliseconds(200));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("space") == 1, "KeepDown still true after 200ms");
        vm.setNow(t0 + std::chrono::milliseconds(600));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("space") == 0, "KeepDown false after 500ms");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.keyboard().dryRun = true;
        Vm vm;
        vm.load(parse("toggle(key.ctrl)=said(\"radio\")\n"));
        bus.beginFrame();
        bus.speech().injectRecognition("radio", 0, false);
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("ctrl") == 1, "toggle on first said");
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        bus.beginFrame();
        bus.speech().injectRecognition("radio", 0, false);
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("ctrl") == 0, "toggle off on second said");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.mouse().dryRun = true;
        Vm vm;
        vm.load(parse("toggle(mouse.leftbutton)=said(\"hold left\")\n"
                      "if said(\"release\")\nmouse.leftbutton = 0\nend if\n"));
        auto say = [&](const char* phrase) {
            bus.beginFrame();
            if (phrase) bus.speech().injectRecognition(phrase, 0, false);
            vm.tick(bus);
            bus.endFrame();
        };
        say("hold left");
        check(bus.get("mouse.leftbutton").isTruthy(), "toggle presses the left button");
        say(nullptr);
        say("release");
        check(!bus.get("mouse.leftbutton").isTruthy(), "release lets the button go");
        say(nullptr);
        say("hold left");
        check(bus.get("mouse.leftbutton").isTruthy(), "toggle presses again after another line released it");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.keyboard().dryRun = true;
        Vm vm;
        vm.load(parse("toggle(key.a)=var.held\n"));
        bus.set("var.held", Value::boolean(true), false);
        for (int i = 0; i < 3; ++i) {
            bus.beginFrame();
            vm.tick(bus);
            bus.endFrame();
        }
        check(bus.keyboard().heldThisFrame().count("a") == 1, "a held condition toggles once, not every frame");
    }
    {
        std::ifstream in("scripts/examples/voice_game.pie");
        if (!in) in.open("../../scripts/examples/voice_game.pie");
        if (!in) in.open("../scripts/examples/voice_game.pie");
        check(static_cast<bool>(in), "open voice_game.pie");
        if (in) {
            std::stringstream ss;
            ss << in.rdbuf();
            Program p = parse(ss.str());
            if (!p.error.empty()) std::cerr << "voice_game parse: " << p.error << " line " << p.errorLine << "\n";
            check(p.error.empty(), "parse full voice_game.pie example");
        }
    }
    {
        Program p = parse("if said(\" driving mode\") then\n"
                          "var.mouse ++\n"
                          "wait 2s\n"
                          "endif\n"
                          "if var.mouse > 1 then\n"
                          "var.mouse = 0\n"
                          "Say(\"Mouse Unlocked\")\n"
                          "endif\n"
                          "if var.mouse = true then\n"
                          "if delta(smooth(mouse.DirectInputx))<-2 then\n"
                          "key.A=1\n"
                          "else key.A=0\n"
                          "if delta(smooth(mouse.DirectInputx))>2 then\n"
                          "key.D=1\n"
                          "else key.D=0\n"
                          "endif\n");
        if (!p.error.empty()) std::cerr << "driving parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse driving mode script");
        check(p.statements.size() == 3, "driving mode is three ifs");
    }
    {
        // Jericho/Witcher 2: four inner ifs end with inline elses and no endif,
        // then the outer if has its own inline else and closes with one endif.
        Program p = parse(
            "if var.mouse = true then\n"
            "   mouse.swallow = true\n"
            "   if delta(smooth(mouse.DirectInputX))<-10 then\n"
            "      key.left=1\n"
            "      else key.left=0\n"
            "   if delta(smooth(mouse.DirectInputX))>10 then\n"
            "      key.right=1\n"
            "      else key.right=0\n"
            "   if delta(smooth(mouse.DirectInputY))<-10\n"
            "      key.up=1\n"
            "      else key.up=0\n"
            "   if delta(smooth(mouse.DirectInputY))>10\n"
            "      key.down=1\n"
            "      else key.down=0\n"
            "    else mouse.swallow = false\n"
            "endif\n");
        if (!p.error.empty())
            std::cerr << "nested inline else parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "nested inline else does not swallow the outer else");
        auto* outer = p.statements.empty() ? nullptr : dynamic_cast<IfStmt*>(p.statements[0].get());
        check(outer && outer->thenBody.size() == 5, "outer if keeps its four nested ifs");
        check(outer && outer->elseBody.size() == 1, "outer else keeps its statement");
        auto* last = outer && outer->thenBody.size() == 5
                         ? dynamic_cast<IfStmt*>(outer->thenBody.back().get())
                         : nullptr;
        check(last && last->elseBody.size() == 1, "last inner if keeps its own else");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        vm.load(parse("var.mouse ++\nvar.mouse ++\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.getVar("mouse").asNumber() == 2, "var.mouse ++ twice");
    }
    {
        Program p = parse("w=1\ns=0\n");
        check(p.error.empty() && p.statements.size() == 2, "w=1 and s=0 are two statements");
        auto* a0 = p.statements.size() >= 1 ? dynamic_cast<AssignStmt*>(p.statements[0].get()) : nullptr;
        auto* a1 = p.statements.size() >= 2 ? dynamic_cast<AssignStmt*>(p.statements[1].get()) : nullptr;
        auto* n0 = a0 ? dynamic_cast<NameExpr*>(a0->target.get()) : nullptr;
        auto* n1 = a1 ? dynamic_cast<NameExpr*>(a1->target.get()) : nullptr;
        check(n0 && n0->name == "w", "first assign target is w");
        check(n1 && n1->name == "s", "second assign target is s");
        Program w = parse("wait 1s\n");
        check(w.error.empty() && w.statements.size() == 1, "wait 1s still parses");
        Program held = parse("if said(\"pull lever\")\nwait .50\ns=1\nend if\n");
        check(held.error.empty(), "wait time does not swallow the next line's s key");
        auto* heldIf = held.statements.empty() ? nullptr : dynamic_cast<IfStmt*>(held.statements[0].get());
        auto* afterWait = heldIf && heldIf->thenBody.size() >= 2 ? dynamic_cast<AssignStmt*>(heldIf->thenBody[1].get()) : nullptr;
        auto* sKey = afterWait ? dynamic_cast<NameExpr*>(afterWait->target.get()) : nullptr;
        check(sKey && sKey->name == "s", "s after wait is an assignment");
        Program unit = parse("wait 1 s\n");
        auto* waitS = unit.statements.empty() ? nullptr : dynamic_cast<WaitStmt*>(unit.statements[0].get());
        auto* waitLit = waitS ? dynamic_cast<LiteralExpr*>(waitS->duration.get()) : nullptr;
        check(unit.error.empty() && waitLit && waitLit->value.unit == "s", "wait 1 s still means seconds");
    }
    {
        Lexer lexer("if said(\"walk\"\nw=1\nendif\nkey.enter =\n");
        Parser parser(lexer.tokenize());
        Program p = parser.parseAll();
        check(!p.errors.empty(), "parseAll reports errors");
        check(!p.error.empty(), "parseAll sets first error");
        check(p.errors[0].column >= 1, "parse errors carry a column");
        check(p.errors[0].message.find("instead of") != std::string::npos ||
                  p.errors[0].message.find("expected") != std::string::npos,
              "parse errors name what was expected");
    }
    {
        Program p = parseAll("Key.A = (1\nKey.B = 2\n");
        check(p.errors.size() == 1, "missing close paren reports one error");
        check(p.statements.size() == 1, "valid line after missing close paren survives");
        check(validateScript(p).size() == p.errors.size(), "recovery does not duplicate the error");
    }
    {
        Program p = parseAll("Key.A =\nKey.B = 2\n");
        check(!p.errors.empty(), "missing assignment value is an error");
        check(p.statements.size() == 1, "valid line after missing value survives");
        check(validateScript(p).size() == p.errors.size(), "missing value is not duplicated");
    }
    {
        Program p = parseAll("said(\"jump\") =>\nKey.A = 1\n");
        check(!p.errors.empty(), "missing arrow target is an error");
        check(p.statements.size() == 1, "valid line after missing arrow target survives");
        check(validateScript(p).size() == p.errors.size(), "missing arrow target is not duplicated");
    }
    {
        Program p = parseAll("Key. = 1; Key.B = 2\n");
        check(!p.errors.empty(), "bad statement before a semicolon is reported");
        check(p.statements.size() == 1, "valid statement after a semicolon survives");
    }
    {
        Program p = parseAll("Key.Enter = said(\"jump\")\n");
        check(validateScript(p).empty(), "clean script has no validation errors");
    }
    {
        Program p = parseAll("Key.A = 1\n"
                             "                                                                                                  a\n"
                             "Key.B = 2\n");
        check(!p.errors.empty(), "stray bare name is a parse error");
        if (!p.errors.empty()) {
            check(p.errors.front().line == 2, "stray bare name error points at its line");
            check(p.errors.front().column == 99, "stray bare name error points at its column");
        }
        check(!validateScript(p).empty(), "stray bare name rejects the whole script");
    }
    {
        Program p = parseAll("Key. = KeepDown(Microphone.Said(\"\"), .10)\n");
        check(!p.errors.empty(), "empty key name is a parse error");
        if (!p.errors.empty())
            check(p.errors.front().message.find("Key.") != std::string::npos,
                  "empty key error names Key");
        check(!validateScript(p).empty(), "empty key name rejects the whole script");
    }
    {
        Program p = parseAll("Key. = KeepDown(Microphone.Said(\"\"), .10)\n"
                             "Key. = KeepDown(Microphone.Said(\"\"), .10)\n");
        check(p.errors.size() >= 2, "each bad key line is reported");
        check(validateScript(p).size() == p.errors.size(), "empty key errors are not duplicated");
    }
    {
        // Recovery keeps good statements available for error marks, but a
        // script with any parse or name error must not be started.
        Program p = parseAll("Key.Space = said(\"jump\")\n@@@\nKey.Enter = said(\"ok\")\n");
        check(!p.errors.empty(), "broken line reports an error");
        check(!p.statements.empty(), "checker still sees good statements");
        check(!validateScript(p).empty(), "broken line rejects the whole script");
    }
    {
        Program p = parse(
            "Key.W = KeepDown(Microphone.Sahid(\"step foward\"), .50)\n"
            "Key.Up = KeeppDown(Microphone.Said(\"go up\"), .10)\n"
            "Keey.Esc = KeepDown(Microphone.Said(\"pause game\"), .10)\n"
            "Mouse.LeftButton = KeepDown(Microphone.Said(\"ok\"), .10)\n");
        check(p.error.empty(), "sabotaged names still parse");
        auto names = checkScriptNames(p);
        bool sawSahid = false, sawKeepp = false, sawKeey = false;
        for (const auto& e : names) {
            // Lexer folds names to lowercase; suggestions keep the usual spelling.
            if (e.message.find("sahid") != std::string::npos && e.message.find("Said") != std::string::npos)
                sawSahid = true;
            if (e.message.find("keeppdown") != std::string::npos &&
                e.message.find("KeepDown") != std::string::npos)
                sawKeepp = true;
            if (e.message.find("keey") != std::string::npos && e.message.find("Key") != std::string::npos)
                sawKeey = true;
        }
        check(sawSahid, "Sahid is flagged as Said typo");
        check(sawKeepp, "KeeppDown is flagged as KeepDown typo");
        check(sawKeey, "Keey is flagged as Key typo");
        check(names.size() >= 3, "all three sabotaged names are reported");
    }
    {
        Program p = parse("Key.Spce = true\n");
        auto names = checkScriptNames(p);
        check(!names.empty(), "unknown key name is reported");
        check(!names.empty() && names.front().message.find("spce") != std::string::npos,
              "unknown key error names Spce");
        check(!validateScript(p).empty(), "unknown key name blocks the script");
    }
    {
        Program p = parse("x = Key.Spce\n");
        check(!checkScriptNames(p).empty(), "unknown key read is reported");
    }
    {
        Program p = parse("Key.ctrl+Spce = true\n"
                          "Key.ctrl+foo = true\n"
                          "Press(Key.ctrl+Spce)\n");
        check(checkScriptNames(p).size() >= 3, "unknown key in a chord is reported");
        check(!validateScript(p).empty(), "unknown key chord blocks the script");
    }
    {
        Program p = parse("Key.ctrl+t = true\n"
                          "Key.ctrl+shift+t = true\n"
                          "Key.A+mouse.leftbutton = true\n"
                          "Key.Unicode0024 = true\n"
                          "Key.Scan5B = true\n"
                          "Press(Key.ctrl+t)\n"
                          "Release(Key.ctrl+t)\n"
                          "Swallow(Key.ctrl+t)\n");
        check(checkScriptNames(p).empty(), "known key names and chords validate");
    }
    {
        Program p = parse("Keyboard.RawInput = true\n"
                          "Keyboard.RepeatFakeKeys = false\n"
                          "Keyboard.RepeatMultipleFakeKeys = false\n"
                          "Keyboard.RepeatRate = 10 Hz\n"
                          "Keyboard.RepeatDelay = 0.4 seconds\n"
                          "x = Keyboard.Count\n"
                          "x = Keyboard.AnyKey\n"
                          "x = Keyboard.ScanCode\n"
                          "x = Keyboard.VK\n"
                          "x = Keyboard.Row\n"
                          "x = Keyboard2.Exists\n"
                          "Key.RawInput = true\n");
        check(checkScriptNames(p).empty(), "documented keyboard fields are not unknown keys");
        check(validateScript(p).empty(), "documented keyboard fields do not block a script");
    }
    {
        Program p = parse("Keyboard.ScanCode = 30\n"
                          "Keyboard.VK = 65\n");
        check(checkScriptNames(p).empty(), "ScanCode and VK can be assigned");
        check(validateScript(p).empty(), "ScanCode and VK assignments do not block a script");
    }
    {
        Program p = parse("Keyboard.Row = 1\n");
        check(!checkScriptNames(p).empty(), "Keyboard.Row is rejected as an assignment target");
        check(!validateScript(p).empty(), "assigning Keyboard.Row blocks the script");
    }
    {
        Program p = parse("Keyboard.Count = 1\n");
        check(!checkScriptNames(p).empty(), "Keyboard.Count is rejected as an assignment target");
        check(!validateScript(p).empty(), "assigning Keyboard.Count blocks the script");
    }
    {
        Program p = parse("debug = RemoveUnits(mouse.DirectInputX)\n"
                          "debug = RemoveUnits(10 cm)\n");
        check(p.error.empty(), "RemoveUnits parses in the documented mouse example");
        check(checkScriptNames(p).empty(), "RemoveUnits is a known function");
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        vm.load(std::move(p));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.get("debug").asNumber() == 10, "RemoveUnits keeps the numeric value");
        check(bus.get("debug").unit.empty(), "RemoveUnits strips the unit");
    }
    {
        Program p = parse("x = NotARealFunction(1)\n");
        check(!checkScriptNames(p).empty(), "unknown function is reported");
        check(!validateScript(p).empty(), "unknown function blocks the script");
    }
    {
        Program p = parse("x = Keyboard.NotAProperty\n");
        check(!checkScriptNames(p).empty(), "unknown keyboard property is reported");
        check(!validateScript(p).empty(), "unknown keyboard property blocks the script");
    }
    {
        // Object calls dispatch by builtin name; properties stay scoped to their object.
        auto errors = [](const char* src) {
            Program p = parse(src);
            return p.error.empty() ? checkScriptNames(p) : std::vector<ParseError>{};
        };
        check(errors("x = Microphone.Abs(-1)\n").empty(), "mic object call dispatches a builtin");
        check(errors("x = Speech.Sin(30)\n").empty(), "speech object call dispatches a builtin");
        check(errors("x = Speech.Sam.Say(\"hi\")\n").empty(),
              "call object path is not read");
        check(!errors("x = Microphone.Text()\n").empty(), "property-only name is not callable");
        check(!errors("x = Microphone.Enabled()\n").empty(), "non-builtin mic call is flagged");
        check(errors("Microphone.Enabled = false\n").empty(), "Microphone.Enabled property is valid");
        check(errors("Speech.Text = \"x\"\n").empty(), "Speech.Text property is valid");
        check(!errors("Microphone.Text = \"x\"\n").empty(), "Microphone.Text property belongs to Speech");
        check(!errors("Speech.Enabled = false\n").empty(), "Speech.Enabled property belongs to Microphone");
        check(errors("x = Speech.Text\n").empty(), "Speech.Text read is valid");
        check(!errors("x = Microphone.Text\n").empty(), "Microphone.Text read belongs to Speech");
        check(!errors("x = Speech.Enabled\n").empty(), "Speech.Enabled read belongs to Microphone");
        check(!errors("x = Microphone.Sahid\n").empty(), "mic property typo on a read is flagged");
        check(!errors("x = Keey.Esc\n").empty(), "unknown device on a read is flagged");
        check(errors("x = X_Input1.A\n").empty(), "underscored controller root is accepted");
        check(!errors("x = Mo_use.LeftButton\n").empty(),
              "underscore does not invent non-controller roots");
        check(errors("x = speech.sam.text\n").empty(), "speech.sam.text read is valid");
        check(errors("x = speech.mike.text\n").empty(), "speech.mike.text read is valid");
        check(errors("speech.sam.text = \"hi\"\n").empty(), "speech.sam.text write is valid");
        check(errors("speech.mike.text = \"hi\"\n").empty(), "speech.mike.text write is valid");
        check(!errors("x = Speech.Sam\n").empty(), "voice name alone is not a property");
        check(!errors("x = Speech.Sam.Txt\n").empty(), "voice text typo is flagged");
        check(!errors("x = Microphone.Sam.Text\n").empty(), "voice text belongs to Speech");
        check(errors("x = Microphone.Audio_Level\n").empty(), "underscored member read is valid");
        check(errors("x = Keey.Sahid(\"x\")\n").size() == 1,
              "unknown object call reports one error");
    }
    {
        // The checker's names come from the Vm dispatch table itself.
        check(builtins::find("keepdown") != nullptr, "dispatch table knows keepdown");
        check(builtins::find("keeppdown") == nullptr, "dispatch table rejects typos");
        bool sawKeepDown = false;
        for (const auto& n : builtins::hintNames())
            if (n == "KeepDown") sawKeepDown = true;
        check(sawKeepDown, "hint names come from the dispatch table");
        check(builtins::find("askedfor") && builtins::find("typeunicode") && builtins::find("arcsin"),
              "alias spellings dispatch");
        std::vector<std::string> keys;
        bool duplicateKeys = false;
        for (const auto& entry : builtins::entries()) {
            if (std::find(keys.begin(), keys.end(), entry.name) != keys.end()) duplicateKeys = true;
            keys.push_back(entry.name);
        }
        check(!duplicateKeys, "dispatch keys are unique");
        check(builtins::find("toggle") && builtins::find("toggle")->assignmentOnly,
              "toggle is an assignment-only registry entry");
        bool sawToggleHint = false;
        for (const auto& n : builtins::hintNames())
            if (n == "Toggle") sawToggleHint = true;
        check(sawToggleHint, "toggle is suggested from the registry");
    }
    {
        // The editor highlighter builds its keyword list from the lexer.
        const auto& keywords = Lexer::keywords();
        auto hasKeyword = [&](const char* want) {
            return std::find(keywords.begin(), keywords.end(), want) != keywords.end();
        };
        check(hasKeyword("elsif") && hasKeyword("xor") && hasKeyword("mod") && hasKeyword("downto") &&
                  hasKeyword("step"),
              "lexer exposes every keyword spelling");
    }
    {
        // Paren-less statement syntax is driven by the registry, not a list.
        const builtins::Entry* hidepie = builtins::find("hidepie");
        const builtins::Entry* beep = builtins::find("beep");
        const builtins::Entry* abs = builtins::find("abs");
        check(hidepie && hidepie->parenlessArgs == 0, "registry marks zero-arg statements");
        check(beep && beep->parenlessArgs == 1, "registry marks one-arg statements");
        check(abs && abs->parenlessArgs == -1, "registry requires parentheses by default");
        Program p = parse("hidepie\nBeep 440\nAddCode\nTimestamp\nChain \"calc\"\n");
        if (!p.error.empty()) std::cerr << "paren-less parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse paren-less command statements");
        const char* wantName[] = {"hidepie", "beep", "addcode", "timestamp", "chain"};
        const size_t wantArgs[] = {0, 1, 0, 0, 1};
        check(p.statements.size() == 5, "one statement per paren-less command");
        for (size_t i = 0; i < p.statements.size() && i < 5; ++i) {
            auto* es = dynamic_cast<const ExprStmt*>(p.statements[i].get());
            auto* call = es ? dynamic_cast<const CallExpr*>(es->expr.get()) : nullptr;
            if (!call) {
                check(false, "paren-less command parses as a call");
                continue;
            }
            check(call->name == wantName[i], "paren-less command keeps its name");
            check(call->args.size() == wantArgs[i], "paren-less command uses the registry arity");
        }
    }
    {
        // Device roots and microphone members come from the device tables too.
        check(deviceRoots::isRoot("xinput2"), "indexed controller root is registered");
        check(deviceRoots::isRoot("keyboard3"), "indexed bus root is registered");
        check(!deviceRoots::isRoot("xinputz"), "unknown device root is rejected");
        auto hasName = [](const std::vector<std::string>& names, const char* want) {
            return std::find(names.begin(), names.end(), want) != names.end();
        };
        check(hasName(deviceRoots::hintNames(), "Joystick"), "controller hints come from the device table");
        check(hasName(deviceRoots::hintNames(), "P5"), "bus hints come from the device table");
        check(hasName(SpeechDevice::memberNames("microphone"), "CompletePhrase"),
              "microphone hints come from the speech table");
        check(hasName(SpeechDevice::memberNames("speech"), "Text"), "speech.text is offered for Speech");
        check(!hasName(SpeechDevice::memberNames("microphone"), "Text"), "speech.text is not a microphone member");
        check(!hasName(SpeechDevice::memberNames("speech"), "Enabled"), "Enabled is not a Speech member");
        DeviceBus bus;
        bus.dryRun = true;
        check(bus.get("microphone.completephrase").kind == ValueKind::String, "microphone members dispatch");
        bus.set("var.probe", Value::number(3), false);
        check(bus.get("var.probe").asNumber() == 3, "bus root dispatch still works");
        check(bus.get("XInput1.Joy1X").kind == ValueKind::Number, "controller root dispatch still works");
        check(bus.get("X_Input1.Joy1X").kind == ValueKind::Number,
              "underscored controller root dispatches");
        check(deviceRoots::isRoot("mouse2") && !deviceRoots::isRoot("mouse2x"),
              "indexed roots require a numeric suffix");
        check(deviceRoots::isRoot("x_input1") && !deviceRoots::isRoot("mo_use"),
              "only controller roots ignore underscores");
        std::vector<std::string> roots;
        bool duplicateRoots = false;
        for (const auto& entry : deviceRoots::entries()) {
            if (std::find(roots.begin(), roots.end(), entry.name) != roots.end()) duplicateRoots = true;
            roots.push_back(entry.name);
        }
        check(!duplicateRoots, "device root keys are unique");
        DeviceBus readOnlyBus;
        readOnlyBus.dryRun = true;
        readOnlyBus.set("mouse2.leftbutton", Value::boolean(true), true);
        check(!readOnlyBus.warnings().empty() &&
                  readOnlyBus.warnings().back() == "Individual mice (mouse2) are read-only.",
              "indexed mouse assignment keeps the old read-only warning");
        check(DeviceBus::isGlobal("debug") && DeviceBus::isGlobal("starting"),
              "bus globals are exposed");
        check(checkScriptNames(parse("debug = 1\nstarting = true\n")).empty(),
              "bus globals pass the checker");
        auto startTypo = checkScriptNames(parse("Startng = true\n"));
        check(!startTypo.empty() && startTypo[0].message.find("Starting") != std::string::npos,
              "starting is suggested from the bus globals");
        check(checkScriptNames(parse("toggle(Key.ctrl) = true\n")).empty(),
              "toggle is a known assignment target");
    }
    {
        Program p = parse("if said(\"walk\") error see me\nw=1\nendif\n");
        check(!p.error.empty(), "junk after said() is a parse error");
        check(p.errorLine == 1, "junk after said() reports line 1");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.beginFrame();
        bus.speech().injectRecognition("go backward halt", 0, false);
        check(bus.speech().said("halt", 2), "halt matches inside go backward halt");
        check(bus.speech().said("go backward", 2), "go backward matches concatenated phrase");
        check(!bus.speech().said("go down", 2), "go down does not match go backward halt");
        bus.beginFrame();
        bus.speech().injectRecognition("walk forward", 0, false);
        check(bus.speech().said("walk", 2), "walk matches walk forward");
        check(bus.speech().said("walk forward", 2), "walk forward exact");
        bus.beginFrame();
        bus.speech().injectRecognition("go backwards", 0, false);
        check(bus.speech().said("go backward", 2), "backwards matches backward");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.speech().setCommandsForTest({"use", "go", "go up"});
        bus.speech().hearForTest("use", 0, true, 10);
        check(bus.speech().said("use", 1), "guess fires use before the utterance closes");
        auto notes = bus.speech().takeProgress();
        bool sawGuess = false;
        for (const auto& n : notes)
            if (n.find("Guess:") != std::string::npos && n.find("use") != std::string::npos) sawGuess = true;
        check(sawGuess, "guess progress names use");

        bus.beginFrame();
        bus.speech().hearForTest("use", 1, false, 10);
        check(!bus.speech().said("use", 1), "final recognition does not fire the guess again");
        notes = bus.speech().takeProgress();
        bool already = false;
        for (const auto& n : notes)
            if (n.find("already guessed") != std::string::npos) already = true;
        check(already, "final result is marked already guessed");

        bus.beginFrame();
        bus.speech().hearForTest("use", 0, true, 20);
        check(bus.speech().said("use", 1), "the next use fires without a one second wait");

        bus.beginFrame();
        bus.speech().hearForTest("go", 0, true, 30);
        check(bus.speech().said("go", 1), "go fires as soon as it is heard");
        check(!bus.speech().said("go", 5), "complete-phrase confidence waits for the finished result");
        bus.speech().hearForTest("go up", 0, true, 30);
        check(!bus.speech().said("go up", 1), "go up never fires when go is a command");

        bus.beginFrame();
        bus.speech().hearForTest("go", 0, true, 35);
        bus.beginFrame();
        bus.speech().hearForTest("go", 1, false, 35);
        check(!bus.speech().said("go", 1), "finished result does not press a guessed word again");
        check(bus.speech().said("go", 5), "finished result satisfies complete-phrase confidence");

        bus.beginFrame();
        bus.speech().hearForTest("go", 1, false, 40);
        check(bus.speech().said("go", 1), "final go fires when it was not a longer command");

        bus.beginFrame();
        bus.speech().hearForTest("use use", 0, true, 50);
        check(bus.speech().said("use", 1), "first use in a repeated phrase fires");
        bus.beginFrame();
        check(bus.speech().said("use", 1), "second use fires on the next frame");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.beginFrame();
        bus.speech().setCommandsForTest({"use item", "use", "go up", "go left", "go right"});
        bus.speech().hearForTest("use item", 1, false, 10);
        check(bus.speech().said("use", 1), "use fires when use item is also a command");
        check(!bus.speech().said("use item", 1), "use item is not listened for when use is a command");

        bus.beginFrame();
        bus.speech().hearForTest("go", 0, true, 20);
        check(!bus.speech().said("go up", 1) && !bus.speech().said("go left", 1), "go alone waits for the second word");
        bus.speech().hearForTest("go left", 0, true, 20);
        check(bus.speech().said("go left", 1), "go left fires once left is heard");
    }
    {
        std::ifstream in("scripts/examples/voice_game.pie");
        if (!in) in.open("../../scripts/examples/voice_game.pie");
        if (!in) in.open("../scripts/examples/voice_game.pie");
        std::stringstream ss;
        ss << in.rdbuf();
        DeviceBus bus;
        bus.dryRun = true;
        bus.keyboard().dryRun = true;
        Vm vm;
        vm.load(parse(ss.str()));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        Program parsed = parse(ss.str());
        auto* walkIf = parsed.statements.empty() ? nullptr : dynamic_cast<IfStmt*>(parsed.statements[0].get());
        check(walkIf && walkIf->thenBody.size() == 6, "walk if has six key assignments");
        bus.beginFrame();
        bus.speech().injectRecognition("walk", 0, false);
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("w") == 1, "voice_game walk holds W");
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("w") == 1, "voice_game walk still holds W next frame");
        bus.beginFrame();
        bus.speech().injectRecognition("go backward", 0, false);
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("s") == 1, "voice_game go backward holds S");
        bus.beginFrame();
        bus.speech().injectRecognition("halt", 0, false);
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("s") == 0, "voice_game halt releases S after go backward");
        check(bus.keyboard().heldThisFrame().count("w") == 0, "voice_game halt releases W");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.speech().setSleepWakeEnabled(true);
        bus.beginFrame();
        bus.speech().injectRecognition("walk", 0, false);
        check(bus.speech().said("walk", 2), "walk works while awake");
        bus.beginFrame();
        bus.speech().injectRecognition("go to sleep", 0, false);
        check(!bus.speech().sleeping(), "low-confidence sleep phrase is ignored");
        bus.speech().injectRecognition("go to sleep", 1, true);
        check(!bus.speech().sleeping(), "partial sleep guess is ignored");
        bus.speech().injectRecognition("go to sleep", 1, false);
        check(bus.speech().sleeping(), "high-confidence go to sleep enters sleep");
        check(!bus.speech().said("walk", 2), "script commands ignored while sleeping");
        bus.beginFrame();
        bus.speech().injectRecognition("walk", 0, false);
        check(!bus.speech().said("walk", 2), "walk still ignored while sleeping");
        bus.beginFrame();
        bus.speech().injectRecognition("wake up", 0, false);
        check(bus.speech().sleeping(), "low-confidence wake phrase is ignored");
        bus.speech().injectRecognition("wake up", 1, false);
        check(!bus.speech().sleeping(), "high-confidence wake up leaves sleep");
        bus.beginFrame();
        bus.speech().injectRecognition("walk", 0, false);
        check(bus.speech().said("walk", 2), "walk works after wake up");
        bus.speech().setSleepWakeEnabled(false);
        bus.beginFrame();
        bus.speech().injectRecognition("go to sleep", 0, false);
        check(!bus.speech().sleeping(), "sleep feature can be disabled");
        bus.beginFrame();
        bus.speech().injectRecognition("walk", 0, false);
        check(bus.speech().said("walk", 2), "commands still work with sleep disabled");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        auto& speech = bus.speech();
        speech.setSleepWakeEnabled(true);
        speech.setSleepPhrase("  Night   Night  ");
        speech.setWakePhrase("good morning");
        check(speech.sleepPhrase() == "night night", "custom sleep phrase is normalized");
        check(speech.wakePhrase() == "good morning", "custom wake phrase is stored");
        check(speech.isSleepWakePhrase("night night") && speech.isSleepWakePhrase("good morning"),
              "custom phrases are recognized as built-ins");
        bus.beginFrame();
        speech.injectRecognition("go to sleep", 1, false);
        check(!speech.sleeping(), "old sleep phrase is ignored after customization");
        speech.injectRecognition("night night", 1, false);
        check(speech.sleeping(), "custom sleep phrase enters sleep");
        bus.beginFrame();
        speech.injectRecognition("wake up", 1, false);
        check(speech.sleeping(), "old wake phrase is ignored after customization");
        speech.injectRecognition("good morning", 1, false);
        check(!speech.sleeping(), "custom wake phrase leaves sleep");
        speech.setSleepPhrase("  ");
        check(speech.sleepPhrase() == SpeechDevice::kDefaultSleepPhrase,
              "empty sleep phrase restores the default");
    }
    {
        Program p = parse("if said(\"left\") then\n  var.speed = [-3, 0]\nend if\n"
                          "if said(\"fast\") then\n  var.speed = var.speed * 2\nend if\n"
                          "mouse.DirectInput2D += var.speed\n");
        if (!p.error.empty()) std::cerr << "vector script parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse DirectInput2D vector script");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.mouse().dryRun = true;
        Vm vm;
        vm.load(parse("var.speed = [3, -2]\nmouse.DirectInput2D += var.speed\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.mouse().get("directinputx").asNumber() == 3, "DirectInput2D += x");
        check(bus.mouse().get("directinputy").asNumber() == -2, "DirectInput2D += y");
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.mouse().get("directinputx").asNumber() == 6, "DirectInput2D += again");
        vm.load(parse("var.speed = [8, 4]\nvar.speed = var.speed / 2\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        auto halved = bus.getVar("speed").asVector();
        check(halved.size() == 2 && halved[0] == 4 && halved[1] == 2, "vector divide by scalar");
    }
    {
        auto tokens = Lexer("q = said('change weapon', 2)\n").tokenize();
        bool sawString = false;
        for (const auto& t : tokens)
            if (t.kind == TokenKind::String && t.text == "change weapon") sawString = true;
        check(sawString, "single-quoted said() string");
        Program p = parse("q = said('change weapon', 2)\n"
                          "if said('pause game', 1) then\n"
                          "  press Esc\n"
                          "  wait 10 ms\n"
                          "  release Esc\n"
                          "end if\n"
                          "if said('grenade',1) then\n"
                          "  press mouse.RightButton\n"
                          "  wait 10 ms\n"
                          "  release mouse.RightButton\n"
                          "end if\n");
        if (!p.error.empty()) std::cerr << "press script parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse press Esc and single-quoted said");
        Program curly = parse(std::string("Key.f = said(\xE2\x80\x9Cpress f\xE2\x80\x9D)\n"));
        check(curly.error.empty(), "curly quotes are strings");
        Program mixed = parse(std::string("if said(\"attack\xE2\x80\x9D)\ne=1\nend if\n"));
        check(mixed.error.empty(), "straight quote closed by a curly quote");
    }
    {
        Program p = parse("if starting then\n  cursor2.visible = false\nendif\n"
                          "mouse.Swallow = true\n"
                          "fakemouse.DirectInputX = mouse1.DirectInputX\n"
                          "if mouse2.present but not var.shown2 then\n"
                          "  cursor2.visible = true\n"
                          "endif\n"
                          "var.deltax2 = Delta(mouse2.DirectInputX)\n"
                          "var.velocity = ([(smooth(var.deltaX2) / 24ms) in inches per second, "
                          "(smooth(var.deltaY2) / 24ms) in inches per second] )\n"
                          "var.speed = |var.velocity|\n"
                          "var.Mouse2x = var.Mouse2x pixels + (var.deltax2 in pixels)\n"
                          "if var.Mouse2x < screen.DesktopLeft then var.Mouse2x = screen.DesktopLeft\n"
                          "Cursor2.PosX = var.Mouse2x\n"
                          "Cursor2.LeftButton = mouse2.LeftButton\n");
        if (!p.error.empty()) std::cerr << "mouse party parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse mouse party constructs");
        check(p.statements.size() >= 8, "mouse party has top-level statements");
    }
    {
        DeviceBus bus;
        bus.dryRun = true;
        bus.mouse().dryRun = true;
        Vm vm;
        vm.load(parse("if starting then\n  var.n = 1\nendif\n"
                      "if var.n = 1 but not var.done then\n  var.done = true\nendif\n"
                      "var.speed = |[3, 4]|\n"
                      "debug = screen.DesktopLeft\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.getVar("n").asNumber() == 1, "starting is true on first frame");
        check(bus.getVar("done").isTruthy(), "but not is logical and");
        check(bus.getVar("speed").asNumber() == 5, "|vector| is magnitude");
        bus.beginFrame();
        vm.load(parse("if starting then var.n = 9\nendif\nvar.x = 1\n"));
        // new load resets VM but bus frames already advanced unless reset
        bus.reset();
        vm.load(parse("if starting then var.n = 9\nendif\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.getVar("n").asNumber() == 9, "starting after bus.reset");
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.getVar("n").asNumber() == 9, "starting false leaves var.n");
    }
    {
        Program p = parse("var.x = MapRange(0, -1, 1, 0, 1)\n"
                          "var.y = 7.5 mod 3.5\n"
                          "var.z = 8 xor 0\n"
                          "Enter = swallow(Left)\n"
                          "if Pressed(Key.A) then var.p = 1\nendif\n");
        if (!p.error.empty()) std::cerr << "manual leftovers parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse MapRange, mod, xor, swallow, Pressed");
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        vm.load(parse("var.x = MapRange(-1, -1, 1, 0, 1)\nvar.y = 7.5 mod 3.5\nvar.z = 2 ^ 3\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.getVar("x").asNumber() == 0, "MapRange -1..1 to 0..1");
        check(bus.getVar("y").asNumber() == 0.5, "7.5 mod 3.5");
        check(bus.getVar("z").asNumber() == 8, "2 ^ 3 is power");
    }
    {
        Program p = parse("var.s = 0\nfor var.i = 1 to 3\n  var.s = var.s + 1\nend for\n"
                          "while var.s < 5 do var.s = var.s + 1\n"
                          "debug = neither false nor false\n"
                          "var.ok = 0 < 0.3 < 1\n"
                          "var.near = 1 ~= 1\n"
                          "var.diff = 1 isn't 2\n"
                          "Osc1.port = 54934\n"
                          "Osc1.broadcast = true\n"
                          "debug = window.Title\n"
                          "debug = screen.WorkAreaWidth\n"
                          "debug = touchpad.x\n"
                          "debug = classic.A\n"
                          "debug = sixaxis.Cross\n"
                          "SendOsc(\"127.0.0.1\", 54934, \"/foo\", 1)\n");
        if (!p.error.empty()) std::cerr << "leftover parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse while/for/neither/between/osc/window");
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        vm.load(parse("var.s = 0\nfor var.i = 1 to 3\n  var.s = var.s + 1\nend for\n"
                      "var.ok = 0 < 0.3 < 1\n"
                      "var.near = 1 ~= 1\n"
                      "var.nn = neither false nor true\n"
                      "osc1.port = 9000\n"
                      "pie.epsilon = 0.01\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.getVar("s").asNumber() == 3, "for 1 to 3 runs three times");
        check(bus.getVar("ok").isTruthy(), "chained 0 < 0.3 < 1");
        check(bus.getVar("near").isTruthy(), "1 ~= 1");
        check(!bus.getVar("nn").isTruthy(), "neither false nor true is false");
        check(bus.get("osc1.port").asNumber() == 9000, "osc1.port stores");
        check(bus.get("pie.epsilon").asNumber() == 0.01, "pie.epsilon stores");
        check(bus.get("window.title").kind == ValueKind::String, "window.Title is a string");
        check(bus.get("screen.workareawidth").asNumber() > 0, "screen.WorkAreaWidth");
        check(bus.warnings().empty(), "window/osc/screen do not warn");
    }
    {
        Program p = parse("Key.End = true\nHidePie\nBeepAsterisk\nvar.u = Unicode0024\n");
        if (!p.error.empty()) std::cerr << "key leftover parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse Key.End, HidePie, Unicode");
        check(KeyboardDevice::isKnownKey("end"), "End is a known key");
        check(KeyboardDevice::isKnownKey("undo"), "Undo is a known key");
        check(KeyboardDevice::isKnownKey("Unicode0024"), "Unicode0024 is a known key");
        check(KeyboardDevice::isKnownKey("Scan5B"), "Scan5B is a known key");
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        vm.load(parse("debug = Key.End\ndebug = mouse.CursorPos\nKalman(1, 2, 3)\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(!vm.hasError(), "Kalman does not abort the script");
        check(bus.get("mouse.cursorpos").kind == ValueKind::Vector, "mouse.CursorPos is a vector");
    }
    {
        struct Alias {
            const char* name;
            unsigned short vk;
            const char* message;
        };
        const Alias aliases[] = {
            {"start", VK_LWIN, "Start maps to VK_LWIN"},
            {"add", VK_ADD, "Add maps to VK_ADD"},
            {"numblock", VK_NUMLOCK, "NumBlock maps to VK_NUMLOCK"},
            {"forwardslash", VK_OEM_2, "Forwardslash maps to VK_OEM_2"},
            {"greaterthan", VK_OEM_PERIOD, "GreaterThan maps to VK_OEM_PERIOD"},
            {"lessthan", VK_OEM_COMMA, "LessThan maps to VK_OEM_COMMA"},
        };
        KeyboardDevice keys;
        keys.dryRun = true;
        for (const Alias& alias : aliases) {
            keys.swallow(alias.name, true);
            check(keys.isSwallowedVk(alias.vk), alias.message);
            keys.swallow(alias.name, false);
        }

        std::string script;
        for (const Alias& alias : aliases) script += "Key." + std::string(alias.name) + " = true\n";
        Program p = parse(script);
        if (!p.error.empty())
            std::cerr << "key alias parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse new key aliases");
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        vm.load(std::move(p));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        const auto& held = bus.keyboard().heldThisFrame();
        bool allHeld = true;
        for (const Alias& alias : aliases) allHeld = allHeld && held.count(alias.name);
        check(allHeld, "new key aliases are held, not ignored");
    }
    {
        KeyboardDevice keys;
        keys.dryRun = true;
        check(!keys.get("rawinput").isTruthy(), "RawInput starts disabled");
        keys.setProperty("rawinput", Value::boolean(true));
        check(keys.get("rawinput").isTruthy(), "RawInput can be enabled and read back");
        keys.setProperty("repeatrate", Value::number(12));
        check(keys.get("repeatrate").asNumber() == 12, "RepeatRate is stored");
        keys.setProperty("repeatdelay", Value::number(0.75));
        check(keys.get("repeatdelay").asNumber() == 0.75, "RepeatDelay is stored");
        keys.setProperty("scancode", Value::number(0x1E));
        keys.setProperty("vk", Value::number('A'));
        keys.setProperty("row", Value::number(3));
        check(keys.get("row").asNumber() == -1, "Row ignores writes and reports no key");
    }
    {
        Program p = parse("Key.ctrl+t = KeepDown(Microphone.Said(\"transform\"), .15)\n"
                          "Key.ctrl+j = KeepDown(Microphone.Said(\"new layer\"), .10)\n"
                          "^C = KeepDown(said(\"copy\"), 0.2)\n");
        if (!p.error.empty()) std::cerr << "combo parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse Key.ctrl+t KeepDown combos");
        check(KeyboardDevice::isKnownKey("ctrl+t"), "ctrl+t is a known combo");
        check(KeyboardDevice::isKnownKey("ctrl+j"), "ctrl+j is a known combo");
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        vm.load(parse("Key.ctrl+t = true\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("ctrl") > 0, "ctrl+t holds ctrl");
        check(bus.keyboard().heldThisFrame().count("t") > 0, "ctrl+t holds t");
        vm.load(parse("var.k = KeepDown(true, .15)\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.getVar("k").isTruthy(), "KeepDown .15 parses as 0.15s");
    }
    {
        Program p = parse("Key.alt+backspace = KeepDown(Microphone.Said(\"undo that\"), .10)\n");
        if (!p.error.empty()) std::cerr << "alt+backspace parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse Key.alt+backspace KeepDown");
        check(KeyboardDevice::isKnownKey("alt+backspace"), "alt+backspace is a known combo");
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        vm.load(parse("Key.alt+backspace = true\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("alt") > 0, "alt+backspace holds alt");
        check(bus.keyboard().heldThisFrame().count("backspace") > 0, "alt+backspace holds backspace");
    }
    {
        Program p = parse(
            "mouse.rightbutton+mouse.leftbutton = KeepDown(Microphone.Said(\"power\"), 1)\n");
        if (!p.error.empty())
            std::cerr << "mouse chord parse: " << p.error << " line " << p.errorLine << "\n";
        check(p.error.empty(), "parse mouse.rightbutton+mouse.leftbutton KeepDown");
        DeviceBus bus;
        bus.dryRun = true;
        Vm vm;
        vm.load(parse("mouse.rightbutton+mouse.leftbutton = true\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.get("mouse.leftbutton").isTruthy(), "mouse chord holds leftbutton");
        check(bus.get("mouse.rightbutton").isTruthy(), "mouse chord holds rightbutton");
        vm.load(parse("mouse.leftbutton+mouse.rightbutton = false\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(!bus.get("mouse.leftbutton").isTruthy(), "mouse chord release clears leftbutton");
        check(!bus.get("mouse.rightbutton").isTruthy(), "mouse chord release clears rightbutton");

        vm.load(parse("Key.A+mouse.leftbutton = true\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.keyboard().heldThisFrame().count("a") > 0, "key+mouse chord holds A");
        check(bus.get("mouse.leftbutton").isTruthy(), "key+mouse chord holds leftbutton");

        vm.load(parse("mouse.leftbutton+RightButton+MiddleButton = true\n"));
        bus.beginFrame();
        vm.tick(bus);
        bus.endFrame();
        check(bus.get("mouse.leftbutton").isTruthy(), "abbreviated mouse chord holds left");
        check(bus.get("mouse.rightbutton").isTruthy(), "abbreviated mouse chord holds right");
        check(bus.get("mouse.middlebutton").isTruthy(), "abbreviated mouse chord holds middle");
    }

    if (g_failed) {
        std::cerr << g_failed << " test(s) failed\n";
        return 1;
    }
    std::cout << "all tests passed\n";
    return 0;
}
