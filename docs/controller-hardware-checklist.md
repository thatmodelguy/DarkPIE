# Controller Hardware Verification

Use the 0.1.9 Windows build, run **DarkPIE as administrator**, and connect one controller type at a time. Start with no other pads, joysticks, or Wii expansions connected so `Any` cannot fall back to a different device.

Open a scratch script and read fields with `debug = FieldName`. The message panel shows the most recent value, so verify one field at a time. Leave a field and confirm it returns to false/zero after release.

## XInput

- [ ] `XInput.Exists` is true for the connected pad.
- [ ] A, B, X, and Y set `Any.A`, `Any.B`, `Any.X`, and `Any.Y`.
- [ ] Start and Back set `Any.Start` and `Any.Select`.
- [ ] LB/RB set `Any.L1` and `Any.R1`.
- [ ] Left and right stick clicks set `Any.L3` and `Any.R3`.
- [ ] Triggers read `0` at rest and approach `1` fully pulled; `Any.LeftTrigger`, `Any.RightTrigger`, and `Any.L2` follow.
- [ ] Left stick up makes `XInput.Joy1Y` negative and down makes it positive. Left/right/up/down directions set the matching `Any.LeftThumb*` fields.
- [ ] Full left-stick deflection sets `Any.Joy1Run`; the right stick sets `Any.RightThumb*` and `Any.Joy2Run` the same way.
- [ ] `Any.R2` follows RB.

## Nunchuk

- [ ] Connect the Nunchuk before starting DarkPIE. `Wiimote.HasNunchuk` is true and `Wiimote.HasClassic` is false.
- [ ] C sets `Any.L1`.
- [ ] Z sets `Any.LeftTrigger` and `Any.L2`.
- [ ] Nunchuk stick left/right/up/down sets the matching `Any.Left`, `Any.Right`, `Any.Up`, `Any.Down`, and `Any.LeftThumb*` fields.
- [ ] Full stick deflection sets `Any.Joy1Run`.
- [ ] `Any.RightThumb*` and `Any.Joy2Run` stay false, with no phantom Classic or right-stick input.

## Classic Controller

- [ ] Connect the Classic Controller before starting DarkPIE. `Wiimote.HasClassic` is true and `Wiimote.HasNunchuk` is false.
- [ ] B sets `Any.A`; A sets `Any.B`; Y sets `Any.X`; X sets `Any.Y`.
- [ ] Plus sets `Any.Start`, Minus sets `Any.Select`, and Home sets `Any.Home`.
- [ ] ZL sets `Any.L1`; ZR sets `Any.R1` and `Any.R2`.
- [ ] L sets `Any.LeftTrigger` and `Any.L2`; R sets `Any.RightTrigger`.
- [ ] D-pad directions set the matching `Any.DPad*`.
- [ ] Left stick sets `Any.LeftThumb*` and `Any.Joy1Run`; right stick sets `Any.RightThumb*` and `Any.Joy2Run`.
- [ ] `Any.L3` and `Any.R3` stay false.

## Wiimote Expansion Detection

- [ ] With no expansion attached, `Wiimote.HasNunchuk`, `Wiimote.HasClassic`, `Wiimote.HasGuitar`, and `Wiimote.HasBalanceBoard` are all false; Nunchuk C/Z do not produce phantom input.
- [ ] Reconnect with a Nunchuk: only `HasNunchuk` becomes true; Classic fields remain inactive.
- [ ] Reconnect with a Classic Controller: only `HasClassic` becomes true; Nunchuk fields remain inactive.
- [ ] Wiimote core buttons and pointer still work with an expansion attached. Remember `Any` maps Wiimote B→`Any.A`, A→`Any.B`, Two→`Any.X`, and One→`Any.Y`.
- [ ] If a hot-plugged expansion is not detected, wait up to 10 seconds, then reconnect the Wiimote and restart the script. Record which expansion and connection order failed.

Record the controller model, connection type (USB/Bluetooth), and any failed step so it can be reproduced.
