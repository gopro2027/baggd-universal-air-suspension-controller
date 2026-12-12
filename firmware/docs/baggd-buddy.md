# baggd Buddy: user guide

baggd Buddy is a small USB stick that lets a wireless game controller drive your **Air Lift
Performance 3P** air suspension. Plug it into a USB power adapter in your car's cigarette lighter or
charging port, pair a controller once, and from then on the sticks raise and lower your car and the
buttons recall your presets.

baggd Buddy has no screen and no buttons. You control it only by how many times you plug it in, and
it shows what it's doing with one status light.

## Contents

- [What you need](#what-you-need)
- [First setup](#first-setup)
- [The status light](#the-status-light)
- [Plug-in shortcuts](#plug-in-shortcuts)
- [Using a controller](#using-a-controller)
- [Compatible controllers](#compatible-controllers)
- [Everyday use](#everyday-use)
- [Troubleshooting](#troubleshooting)

## What you need

- An Air Lift Performance **3P** management system already installed and working.
- A USB power source in the car: a USB socket, or a USB adapter in the cigarette lighter or 12 V
  socket. Any adapter that can charge a phone is enough.
- A wireless game controller (see [Compatible controllers](#compatible-controllers)).

## First setup

You do this once. baggd Buddy remembers your manifold and controller afterwards, even when it's
unplugged.

1. **Put your 3P manifold in pairing mode** by following the pairing procedure in Air Lift's 3P
   documentation. The manifold only accepts a new device while it's in pairing mode.
2. **Plug baggd Buddy in** and leave it plugged in. The light blinks **once per second** while it
   looks for the manifold.
3. baggd Buddy connects to the **first 3P manifold it finds** and remembers it. Do the first setup
   away from other cars with a 3P system.
4. Once connected, the light changes to **two quick blinks, then a pause**. baggd Buddy is now
   waiting for a controller.
5. **Put your controller in pairing mode** (see the table under
   [Compatible controllers](#compatible-controllers)).
6. When the controller connects, it **rumbles** and the light turns **solid**. You're ready to go.

While no controller is paired, baggd Buddy stays ready to pair one for as long as it takes. There's
no rush at step 5.

## The status light

| Light | What it means |
|---|---|
| **Solid** | Connected to your manifold and ready. Controllers can drive the suspension. |
| **1 blink per second** | Looking for, or connecting to, your manifold. |
| **2 quick blinks, then a pause** (repeating every second) | Waiting for a controller to pair. |
| **Rapid flashing** (10 per second) for 10 seconds | Reset done: the manifold and all controllers have been forgotten. |
| **Off** | No power. Check the USB adapter and the car's socket. |

## Plug-in shortcuts

To pair another controller or reset baggd Buddy, you plug it in a set number of times in a row.

**How to do one "quick plug-in":** plug baggd Buddy in, wait about **1 second**, then unplug it.
Do the next one straight away: each unplug must come **within 5 seconds** of plugging in, or
the count starts over.

| Plug in | What happens |
|---|---|
| **Once**, and leave it in | Normal start: connects to your saved manifold. |
| **3 times**, leaving it in on the 3rd | **Pair another controller.** The light shows 2 quick blinks, then a pause, for up to 60 seconds. Put your new controller in pairing mode during that time. |
| **5 times**, leaving it in on the 5th | **Reset.** Forgets your manifold and every paired controller. The light flashes rapidly for 10 seconds to confirm. |

After a reset, baggd Buddy starts over as if new. Do the [first setup](#first-setup) again,
including putting the manifold in pairing mode.

> The count only goes up when baggd Buddy is actually plugged in. If it ever restarts by itself,
> that restart doesn't count towards a reset.

## Using a controller

| Control | What it does |
|---|---|
| Left stick left / right | Driver side up / down |
| Left stick up / down | Front up / down |
| Right stick right / left | Passenger side up / down |
| Right stick up / down | Rear up / down |
| Hold **B** (or Circle) | The left stick works the rear and passenger side instead (for one-stick controllers) |
| **L1 + R1** together | Arm or disarm the controller. A disarmed controller can't move the car. |
| Hold **R2**, then D-pad down / left / up / right | Recall preset 1 / 2 / 3 / 4 |
| Hold **R2**, then **Y** (or Triangle) | Recall preset 5 |
| **Home / PS** button | Disconnect the controller |

**Good to know:**

- The air only moves while you hold a stick. Let go and it stops.
- The 3P moves in one direction at a time (all up or all down). If you ask for up and down at once,
  the first request wins until you let it go.
- **Drive lock:** while the manifold reports the car is moving, the sticks and presets are
  blocked. The controller **buzzes for as long as you hold a stick** to tell you it's blocked, and
  stops the moment you let go. A preset press gives one short buzz.
- Presets only run when the 3P is calibrated and the car isn't moving.
- The controller **rumbles** when it connects, when you arm or disarm it (a long rumble for armed,
  a short one for disarmed), and when a preset starts.
- Up to **4 controllers** can be paired. Up to 3 can be connected at the same time, and only 2
  of those can be PlayStation, Switch (original), Wii or 8BitDo controllers.

## Compatible controllers

baggd Buddy supports both kinds of Bluetooth that game controllers use, so most popular controllers
work. Controller names below are the makers' trademarks.

| Controller | How to put it in pairing mode |
|---|---|
| PlayStation 5 DualSense / DualSense Edge | Hold **Create + PS** until the light bar flashes quickly |
| PlayStation 4 DualShock 4 | Hold **Share + PS** until the light bar flashes quickly |
| Xbox Wireless Controller (Series X\|S, One with Bluetooth) | Hold the **pair button** on top until the Xbox logo flashes quickly |
| Nintendo Switch Pro Controller | Hold the small **sync button** on top until the lights run back and forth |
| Nintendo Switch Joy-Con | Hold the **sync button** on the rail. Each Joy-Con is its own controller. |
| Nintendo Switch 2 Pro Controller / Joy-Con 2 | Hold the **sync button** |
| 8BitDo controllers | Use the controller's Bluetooth pairing mode (see its manual) |
| Steam Controller, Stadia Controller | Use the controller's Bluetooth pairing mode (Stadia needs Google's Bluetooth firmware update) |
| Wii Remote / Wii U Pro | Press the red **sync button** |

Many other Bluetooth controllers also work. A controller that's already paired reconnects by
itself when you turn it on; you don't need pairing mode again.

## Everyday use

- **Leave it plugged in.** It starts by itself whenever the socket has power and connects to your
  manifold within a few seconds.
- **Turn your controller on** (press Home / PS). It reconnects, rumbles, and is ready.
- If your car's socket stays powered when the car is off, baggd Buddy stays on too and draws a small
  but constant current. Unplug it if the car will sit for more than a few days.
- Only the paired manifold and paired controllers can connect. Other people's controllers are
  ignored.

## Troubleshooting

| Problem | Try this |
|---|---|
| Light blinks once per second and never goes solid | baggd Buddy can't reach the manifold. Check the 3P has power. Make sure the official app or another remote isn't connected to it: the manifold talks to one device at a time. After a reset, put the manifold back in pairing mode. |
| Light is solid but the controller won't connect | Turn the controller off and on. If it still doesn't connect, it isn't paired: do the 3-plug-in shortcut and pair it again. |
| Controller connects but the sticks do nothing | Press **L1 + R1** once: the controller may be disarmed. If it buzzes while you hold a stick, drive lock is on because the manifold thinks the car is moving. |
| Presets don't run | The 3P must be calibrated and the car stopped. |
| Pairing a new controller doesn't work | Make sure the light shows 2 quick blinks before putting the controller in pairing mode, and that fewer than 4 controllers are paired. If 4 are already paired, reset and pair the ones you want again. |
| Wrong manifold, or start over | Do the 5-plug-in reset, then the first setup again. |

---

baggd is an independent product and is not affiliated with, endorsed by, or sponsored by Air Lift
Company or any game controller maker. Air Lift, Air Lift Performance and 3P are trademarks of Air
Lift Company; other product names are trademarks of their respective owners.
