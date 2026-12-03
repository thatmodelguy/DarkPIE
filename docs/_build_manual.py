"""Build the DarkPIE user manual PDF. Run from the repo: python docs/_build_manual.py"""

from pathlib import Path

from fpdf import FPDF

OUT = Path(__file__).with_name("DarkPIE User Manual.pdf")
SEGOE = r"C:\Windows\Fonts\segoeui.ttf"
SEGOE_B = r"C:\Windows\Fonts\segoeuib.ttf"
SEGOE_I = r"C:\Windows\Fonts\segoeuii.ttf"
CONSOLAS = r"C:\Windows\Fonts\consola.ttf"
NAVY = (22, 52, 78)
INK = (32, 34, 38)
MUTED = (80, 86, 94)
RULE = (22, 52, 78)
CODE_BG = (244, 246, 248)
CODE_INK = (28, 36, 44)


class Manual(FPDF):
    def header(self):
        if self.page_no() <= 2:
            return
        self.set_font("Segoe", "", 9)
        self.set_text_color(*MUTED)
        self.cell(0, 8, "DarkPIE User Manual", align="L")
        self.set_draw_color(*RULE)
        self.set_line_width(0.2)
        y = self.get_y() + 8
        self.line(self.l_margin, y, self.w - self.r_margin, y)
        self.ln(12)

    def footer(self):
        if self.page_no() == 1:
            return
        self.set_y(-14)
        self.set_font("Segoe", "", 9)
        self.set_text_color(*MUTED)
        self.cell(0, 8, str(self.page_no()), align="C")

    def body(self):
        self.set_font("Segoe", "", 11)
        self.set_text_color(*INK)

    def ensure(self, height):
        if self.get_y() + height > self.page_break_trigger:
            self.add_page()

    def h1(self, title):
        self.ensure(40)
        self.start_section(title)
        self.ln(1)
        self.set_font("Segoe", "B", 16)
        self.set_text_color(*NAVY)
        self.multi_cell(0, 8, title, new_x="LMARGIN", new_y="NEXT")
        self.set_draw_color(*RULE)
        self.set_line_width(0.45)
        y = self.get_y() + 1
        self.line(self.l_margin, y, self.w - self.r_margin, y)
        self.ln(5)
        self.body()

    def h2(self, title):
        self.ensure(36)
        self.ln(1)
        self.set_font("Segoe", "B", 13)
        self.set_text_color(*NAVY)
        self.multi_cell(0, 7, title, new_x="LMARGIN", new_y="NEXT")
        self.ln(1)
        self.body()

    def p(self, text):
        self.body()
        self.multi_cell(0, 6, text, new_x="LMARGIN", new_y="NEXT")
        self.ln(2)

    def bullets(self, items):
        self.body()
        for item in items:
            self.ensure(12)
            x = self.l_margin
            self.set_x(x)
            self.cell(6, 6, "•")
            self.multi_cell(0, 6, item, new_x="LMARGIN", new_y="NEXT")
            self.ln(1)
        self.ln(1)

    def code(self, text):
        lines = text.rstrip().splitlines() or [""]
        self.ensure(len(lines) * 5 + 12)
        self.set_font("Consolas", "", 9.5)
        self.set_fill_color(*CODE_BG)
        self.set_text_color(*CODE_INK)
        self.multi_cell(0, 5, text.rstrip() + "\n", fill=True, new_x="LMARGIN", new_y="NEXT")
        self.ln(3)
        self.body()


def render_toc(pdf, outline):
    pdf.set_y(28)
    pdf.set_font("Segoe", "B", 16)
    pdf.set_text_color(*NAVY)
    pdf.cell(0, 10, "Contents", new_x="LMARGIN", new_y="NEXT")
    pdf.ln(4)
    pdf.set_font("Segoe", "", 12)
    pdf.set_text_color(*INK)
    for section in outline:
        if section.level != 0:
            continue
        title = section.name
        page = str(section.page_number)
        pdf.set_font("Segoe", "", 12)
        pdf.cell(pdf.epw - 12, 8, title)
        pdf.cell(12, 8, page, align="R", new_x="LMARGIN", new_y="NEXT")


def build():
    pdf = Manual(format="Letter")
    pdf.set_title("DarkPIE User Manual")
    pdf.set_author("DarkPIE")
    pdf.set_auto_page_break(auto=True, margin=18)
    pdf.set_margins(20, 18, 20)
    pdf.add_font("Segoe", "", SEGOE)
    pdf.add_font("Segoe", "B", SEGOE_B)
    pdf.add_font("Segoe", "I", SEGOE_I)
    pdf.add_font("Consolas", "", CONSOLAS)

    # Cover
    pdf.add_page()
    pdf.ln(48)
    pdf.set_font("Segoe", "B", 36)
    pdf.set_text_color(*NAVY)
    pdf.cell(0, 16, "DarkPIE", align="C", new_x="LMARGIN", new_y="NEXT")
    pdf.ln(4)
    pdf.set_font("Segoe", "", 18)
    pdf.set_text_color(*INK)
    pdf.cell(0, 10, "User Manual", align="C", new_x="LMARGIN", new_y="NEXT")
    pdf.ln(8)
    pdf.set_draw_color(*RULE)
    pdf.set_line_width(0.6)
    mid = pdf.w / 2
    pdf.line(mid - 28, pdf.get_y(), mid + 28, pdf.get_y())
    pdf.ln(10)
    pdf.set_font("Segoe", "", 12)
    pdf.set_text_color(*MUTED)
    pdf.multi_cell(
        0,
        7,
        "A Windows script host for voice commands, keyboard and mouse input,\n"
        "game controllers, MIDI, and OSC.\n\n"
        "Scripts use the same language as GlovePIE.",
        align="C",
    )

    pdf.add_page()
    pdf.insert_toc_placeholder(render_toc, pages=1)

    pdf.h1("1. About DarkPIE")
    pdf.p(
        "DarkPIE runs small scripts that connect the way you play to the keys, mouse buttons, "
        "and other outputs a game or program expects. You write the rules once, press Run, and "
        "DarkPIE keeps checking them while the script is running."
    )
    pdf.p(
        "The script language is the GlovePIE language. A script is a text file, usually saved "
        "with the .pie extension. Many GlovePIE scripts open and run as they are. Names are not "
        "case-sensitive: Key.E and key.e are the same key."
    )
    pdf.p("A script can listen to, or drive, any of these:")
    pdf.bullets([
        "Speech. DarkPIE listens for the phrases you write in the script.",
        "Keyboard. Read keys you press, or send keys to another program.",
        "Mouse. Read movement and buttons, or send clicks, wheel movement, and cursor motion.",
        "Game controllers. Xbox pads, DirectInput joysticks, and Wii remotes.",
        "MIDI. Notes and controls from a MIDI keyboard or other MIDI device.",
        "OSC. Simple network messages used by some music and control software.",
    ])
    pdf.p(
        "DarkPIE is a command program. It is built to hear the phrases in your script, such as "
        "\"use\" or \"reload\". It does not take dictation, and it will not type out a paragraph "
        "you speak."
    )

    pdf.h1("2. Starting the program")
    pdf.p(
        "Start DarkPIE before you start the game when you can. For a fullscreen game to receive "
        "keys and mouse clicks, run DarkPIE as administrator. Right-click DarkPIE.exe and choose "
        "Run as administrator. GlovePIE has the same requirement."
    )
    pdf.p("The first time you use speech:")
    pdf.bullets([
        "Open the Microphone menu and choose the microphone you want. A headset microphone, close to your mouth, is the usual choice for games.",
        "Open the Speech menu and choose Set Up Microphone if Windows has not been through its microphone wizard.",
        "Choose Train Speech Recognition and read the training text. Training improves the Windows voice profile that DarkPIE uses.",
        "That profile is the classic Windows Speech Recognition profile for your Windows account. Training in Voice Access does not change it.",
    ])

    pdf.h1("3. The window")
    pdf.p("The window has a script editor on top and a message area underneath.")
    pdf.bullets([
        "File. New, Open, Save, Save As, and a list of recent scripts.",
        "Script. Run, Stop, and Check for Errors. Search and Replace is here as well.",
        "Speech. Sleep / Wake Commands, speech training, microphone setup, and Windows speech settings.",
        "Microphone. The input devices Windows currently offers. The choice is remembered.",
        "Run, Stop, and Check for Errors buttons sit above the editor.",
        "The lower panel shows status, errors, and the phrases DarkPIE heard.",
    ])
    pdf.p("Keyboard shortcuts:")
    pdf.bullets([
        "F5 runs the script in the current tab.",
        "F6 stops it.",
        "F7 checks the script and reports problems without running it.",
        "Ctrl+F opens search. F3 finds the next match.",
    ])

    pdf.h1("4. Running a script")
    pdf.p(
        "Open a .pie file, or start a new tab and type a script. Press F5 or the Run button. "
        "The status line changes from Stopped to Running. Press F6 or Stop when you are finished. "
        "Closing DarkPIE also stops the script and releases keys it was holding."
    )
    pdf.p(
        "While a script runs, DarkPIE reads it again and again, many times a second. A line such "
        "as Key.W = true holds W down for as long as that line stays true. A spoken phrase is "
        "true for the moment it is recognized. Use KeepDown, described later, when you want the "
        "key to stay down long enough for the game to notice."
    )
    pdf.p(
        "Lines that begin with // are comments. DarkPIE ignores them. Use comments to label "
        "sections of a long script."
    )
    pdf.code("// Hold E for a short tap when I say use\nKey.E = KeepDown(said(\"use\"), 0.10)")

    pdf.h1("5. How a script is written")
    pdf.h2("Assignments")
    pdf.ensure(70)
    pdf.p(
        "Most lines set an output equal to an input. The left side is what DarkPIE controls. "
        "The right side is the condition."
    )
    pdf.code("Key.Space = said(\"jump\")\nMouse.LeftButton = XInput.RightTrigger > 0.5")
    pdf.p(
        "You can also set a key by its short name. These two lines both control the E key:"
    )
    pdf.code("Key.E = said(\"use\")\ne = said(\"use\")")
    pdf.h2("Variables")
    pdf.p(
        "var stores a value of your own. It is useful when one phrase should change what a later "
        "part of the script does."
    )
    pdf.code("if said(\"fight\") then\n  var.fighting = true\nend if\nif var.fighting then\n  Mouse.LeftButton = true\nend if")
    pdf.h2("If, wait, and loops")
    pdf.p(
        "if runs the lines inside it while its condition is true. end if closes the block. "
        "else and elseif are available. then is optional."
    )
    pdf.code("if said(\"open notepad\") then\n  Press(Key.LeftWindows)\n  wait 100 ms\n  Type(\"notepad\")\n  Press(Key.Enter)\nend if")
    pdf.p(
        "wait pauses the script. You can write milliseconds or seconds: wait 100 ms and wait 0.5 "
        "are both fine. The rest of the script continues after the wait finishes."
    )
    pdf.p("and, or, and not combine conditions. true and false are the usual on and off values.")
    pdf.code("Key.Shift = said(\"sprint\") or XInput.LeftTrigger > 0.5")
    pdf.h2("Functions you will use often")
    pdf.bullets([
        "said(\"phrase\") is true when that phrase was just recognized.",
        "KeepDown(condition, seconds) stays true for the given time after the condition fires. 0.10 is one tenth of a second.",
        "toggle(Key.Ctrl) = said(\"radio\") flips Ctrl on with one phrase and off with the next.",
        "Press(Key.Enter) taps a key. Release(Key.Enter) lets it up.",
        "Type(\"hello\") types that text.",
        "say(\"Ready\") speaks through the Windows voice.",
        "debug = \"hello\" prints a line in the message panel. debug = Microphone.CompletePhrase shows the last finished phrase.",
    ])

    pdf.h1("6. Speech")
    pdf.p(
        "DarkPIE uses the classic Windows Speech Recognition engine, the same family GlovePIE uses. "
        "It does not use Windows Voice Access. It runs its own copy of the engine, so it does not "
        "open the Windows Speech Recognition window. It does use your Windows voice profile, so "
        "training from the Speech menu helps DarkPIE as well."
    )
    pdf.p(
        "Only phrases that appear in the script are listened for. If the script contains \"use\", "
        "\"reload\", and \"flashlight\", those are the commands. Ordinary conversation is ignored."
    )
    pdf.p(
        "A command can fire as soon as the phrase matches, before you have finished a long pause. "
        "The message panel shows a line beginning with Guess when that happens. If the same phrase "
        "is confirmed a moment later, the panel says it was already guessed, and the key is not "
        "pressed a second time for that one utterance. Saying the word again does fire it again."
    )
    pdf.h2("Writing a voice command")
    pdf.p("The usual form holds a key for a short, reliable tap:")
    pdf.code("Key.E = KeepDown(said(\"use\"), 0.10)\nKey.R = KeepDown(Microphone.Said(\"reload\"), 0.10)")
    pdf.p(
        "said and Microphone.Said are the same function. A second number asks the recognizer to be "
        "more sure. Leave it off for normal play. A larger number is stricter."
    )
    pdf.code("Key.F1 = said(\"fire\", 2) or said(\"shoot\", 2)")
    pdf.p(
        "Several phrases can share one key. Where the same key is set by more than one line, "
        "write the lines so they agree, or use if blocks when the actions differ."
    )
    pdf.h2("Hearing what the script heard")
    pdf.code("debug = Microphone.CompletePhrase")
    pdf.p(
        "PartialPhrase is the phrase still being recognized. The message panel also prints Guess "
        "and Recognised lines on its own while a script is running."
    )

    pdf.h1("7. Start and stop listening")
    pdf.p(
        "Voice commands can be paused without stopping the script. This is useful when you need "
        "to talk to someone, or when a video is playing, and you do not want a word to press a key."
    )
    pdf.p(
        "On the Speech menu, leave Sleep / Wake Commands checked. That item is on by default."
    )
    pdf.bullets([
        "Say \"go to sleep\" to stop script voice commands. DarkPIE speaks \"Sleeping\". The microphone stays on.",
        "Say \"wake up\" to listen for script phrases again. DarkPIE speaks \"Ready\".",
        "While speech is sleeping, said() in your script stays false. \"wake up\" is still heard.",
        "Uncheck Sleep / Wake Commands on the Speech menu if you do not want these two phrases.",
    ])
    pdf.p(
        "You do not put \"go to sleep\" or \"wake up\" in the script. DarkPIE adds them when the "
        "menu item is checked. Stopping the script with F6 is separate: that stops the whole script, "
        "not only the microphone."
    )

    pdf.h1("8. Keyboard")
    pdf.p(
        "Key names follow the GlovePIE names. Letters and digits are Key.A through Key.Z and "
        "Key.0 through Key.9. Other common names include Key.Space, Key.Enter, Key.Esc, Key.Tab, "
        "Key.Shift, Key.Ctrl, Key.Alt, the arrow keys, and Key.F1 through Key.F12."
    )
    pdf.code("Key.W = said(\"forward\")\nKey.Space = KeepDown(said(\"jump\"), 0.10)\nKey.Ctrl+T = KeepDown(said(\"radio\"), 0.15)")
    pdf.p(
        "A chord such as Key.Ctrl+T holds the modifier and the key together. Left and right "
        "modifiers have their own names when you need them: Key.LeftCtrl, Key.RightShift, and so on."
    )
    pdf.p("Reading the real keyboard uses the same names. This is true while you are holding W:")
    pdf.code("if Key.W then\n  debug = \"W is down\"\nend if")
    pdf.p("Press, Release, and Type are for a sequence inside an if block:")
    pdf.code("if said(\"hello\") then\n  say(\"Ready\")\n  Type(\"hello\")\n  Press(Key.Enter)\nend if")

    pdf.h1("9. Mouse")
    pdf.p("Mouse buttons, the wheel, and the cursor use the Mouse object.")
    pdf.code(
        "Mouse.LeftButton = KeepDown(said(\"fire\"), 0.10)\n"
        "Mouse.RightButton = KeepDown(said(\"aim\"), 0.10)\n"
        "Mouse.MiddleButton = said(\"weapon wheel\")\n"
        "Mouse.WheelUp = KeepDown(said(\"scroll up\"), 0.10)\n"
        "Mouse.WheelDown = KeepDown(said(\"scroll down\"), 0.10)"
    )
    pdf.p("Side buttons are Mouse.XButton1 and Mouse.XButton2.")
    pdf.p(
        "Mouse.WheelUp, Mouse.WheelDown, Mouse.WheelLeft, and Mouse.WheelRight are true for "
        "the frame when the wheel moves. Read them to trigger keys, or assign them to send "
        "wheel movement."
    )
    pdf.p(
        "Mouse.CursorPosX and Mouse.CursorPosY are the cursor position in pixels. You can read "
        "them or set them. Setting Mouse.LeftButton presses the button until you set it back to false."
    )
    pdf.code(
        "if said(\"throw\") then\n"
        "  Mouse.RightButton = true\n"
        "  wait 0.50\n"
        "  Mouse.LeftButton = true\n"
        "  wait 0.10\n"
        "  Mouse.LeftButton = false\n"
        "  Mouse.RightButton = false\n"
        "end if"
    )
    pdf.p("toggle flips a button each time the phrase is recognized:")
    pdf.code("toggle(Mouse.RightButton) = said(\"aim\")")

    pdf.h1("10. Controllers")
    pdf.p(
        "Controller values are numbers or on/off buttons. Sticks are usually in the range -1 to 1. "
        "Triggers on an Xbox pad run from 0 at rest to 1 fully pulled. Up to four Xbox pads are "
        "numbered XInput1 through XInput4. XInput and Xbox mean the first pad."
    )
    pdf.h2("Xbox and other XInput pads")
    pdf.code(
        "Key.Space = XInput.A\n"
        "Key.Shift = XInput.LeftThumb\n"
        "Mouse.LeftButton = XInput.RightTrigger > 0.4\n"
        "Key.W = XInput.Joy1Y < -0.5"
    )
    pdf.p(
        "Buttons include A, B, X, Y, Start, Back, Up, Down, Left, Right, LeftShoulder, "
        "RightShoulder, LeftThumb, and RightThumb. Joy1X and Joy1Y are the left stick, and Joy2X "
        "and Joy2Y are the right stick. Positive Y on either stick means down, as in GlovePIE; up "
        "is negative. Vibration1 and Vibration2 can be set from 0 to 1."
    )
    pdf.h2("Joysticks and DirectInput gamepads")
    pdf.p(
        "Joystick, Joy, and Sixaxis read a DirectInput device. Joystick1 is the first, Joystick2 "
        "the second. Axes include X, Y, Z, Roll, Pitch, and Yaw. Buttons are Button1, Button2, "
        "and so on. Exists tells you the pad is connected."
    )
    pdf.code(
        "if Joystick.Exists then\n"
        "  Key.W = Joystick.Y < -0.5\n"
        "  Key.S = Joystick.Y > 0.5\n"
        "  Key.Space = Joystick.Button1\n"
        "end if"
    )
    pdf.h2("Any controller")
    pdf.p(
        "Any checks an Xbox pad, then a joystick, then a Wii remote, and uses the first one that "
        "has the control. It is a convenient way to write one script for more than one pad."
    )
    pdf.code("Key.Enter = Any.A or Any.Start")
    pdf.h2("Wii remote")
    pdf.p(
        "Wiimote reads a connected Wii remote. Nunchuk, Classic, Guitar, and BalanceBoard read "
        "those extensions. Buttons include Wiimote.A, Wiimote.B, Wiimote.Home, Wiimote.Plus, and "
        "Wiimote.Minus. PointerX and PointerY are the infrared pointer. Pitch and Roll are the tilt."
    )
    pdf.h2("PPJoy")
    pdf.p(
        "PPJoy is an output. If PPJoy is installed, a script can set PPJoy axes and buttons so "
        "another program sees a virtual joystick. ControlPanelPPJoy opens the PPJoy control panel."
    )

    pdf.h1("11. MIDI and OSC")
    pdf.h2("MIDI")
    pdf.p(
        "Midi reads and sends MIDI. Notes are written by name, such as Midi.C4. Channel1 through "
        "Channel16 select the channel. Setting a note turns it on. Setting it back to false turns it off."
    )
    pdf.code("Midi.C4 = Key.A\nMidi.Channel1.C4 = said(\"play\")")
    pdf.h2("OSC")
    pdf.p(
        "OSC1 through OSC8 are network slots. Set the address and port, then turn listening on. "
        "SendOsc sends one message to an address and port. BroadcastOsc sends it to the whole network. "
        "An incoming address can be read back from the slot."
    )
    pdf.code(
        "OSC1.IP = \"127.0.0.1\"\n"
        "OSC1.Port = 53000\n"
        "OSC1.ListenPort = 53001\n"
        "OSC1.Listening = true\n"
        "SendOsc(\"127.0.0.1\", 53000, \"/jump\", 1)"
    )

    pdf.h1("12. Example scripts")
    pdf.p("Each example is a complete script. Paste one into a new tab and press F5.")
    pdf.h2("Voice command to a key")
    pdf.code(
        "// Say use, reload, or jump.\n"
        "Key.E = KeepDown(said(\"use\"), 0.10)\n"
        "Key.R = KeepDown(said(\"reload\"), 0.10)\n"
        "Key.Space = KeepDown(said(\"jump\"), 0.10)"
    )
    pdf.h2("Walk, then stop")
    pdf.code(
        "if said(\"walk\") then\n"
        "  var.walking = true\n"
        "end if\n"
        "if said(\"halt\") then\n"
        "  var.walking = false\n"
        "end if\n"
        "Key.W = var.walking"
    )
    pdf.h2("A phrase that types and speaks")
    pdf.code(
        "if said(\"hello\") then\n"
        "  say(\"Ready\")\n"
        "end if\n"
        "if said(\"open notepad\") then\n"
        "  Press(Key.LeftWindows)\n"
        "  wait 100 ms\n"
        "  Type(\"notepad\")\n"
        "  Press(Key.Enter)\n"
        "end if"
    )
    pdf.h2("Xbox pad to keyboard and mouse")
    pdf.code(
        "Key.W = XInput.Joy1Y < -0.5\n"
        "Key.S = XInput.Joy1Y > 0.5\n"
        "Key.A = XInput.Joy1X < -0.5\n"
        "Key.D = XInput.Joy1X > 0.5\n"
        "Key.Space = XInput.A\n"
        "Mouse.LeftButton = XInput.RightTrigger > 0.4\n"
        "Mouse.RightButton = XInput.LeftTrigger > 0.4"
    )
    pdf.h2("See the last phrase in the message panel")
    pdf.code("debug = Microphone.CompletePhrase")
    pdf.p(
        "Two longer samples ship with the program in the scripts\\examples folder: voice_keys.pie "
        "and voice_game.pie. voice_game.pie is a full set of game phrases for movement, combat, "
        "and menus."
    )

    pdf.h1("13. If something does not work")
    pdf.bullets([
        "The game ignores keys. Close DarkPIE, start it with Run as administrator, then run the script again.",
        "Nothing is heard. Check the Microphone menu, and confirm the script is running. Say a phrase that is written in the script.",
        "Commands fired, then stopped. You may have said \"go to sleep\". Say \"wake up\". The status line shows sleeping when voice commands are paused.",
        "A word is missed or confused with another. Train Speech Recognition from the Speech menu. Short, distinct phrases work better than phrases that share the same first word.",
        "A phrase that is also the start of a longer one waits. If the script has both \"go\" and \"go up\", DarkPIE waits to see which one you mean.",
        "The message panel shows an error. Press F7 to check the script. The line number is included in the message.",
        "A key stays down. Press F6 to stop the script. Stopping releases keys and mouse buttons the script was holding.",
    ])

    pdf.h1("14. A few GlovePIE devices are not included")
    pdf.p(
        "DarkPIE covers the devices most scripts use. A few older GlovePIE devices have no driver "
        "here. A script that mentions one of them still loads. That device reads as off, and the "
        "message panel names it once:"
    )
    pdf.bullets([
        "P5 glove",
        "Kinect",
        "TrackIR",
        "Novint Falcon",
        "Spaceball",
        "Rower",
        "BD remote",
    ])
    pdf.p(
        "Keyboard, mouse, speech, XInput, DirectInput joysticks, Wii remotes, PPJoy, MIDI, and OSC "
        "are the supported set."
    )

    pdf.output(str(OUT))
    print(f"wrote {OUT} pages={pdf.pages_count}")


if __name__ == "__main__":
    build()
