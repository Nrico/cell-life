![Cell Life's page, showing the pond on its first day](images/hero.webp)

# Cell Life

A drop of pond water that lives on a tiny screen. The cells in it feed, breathe, divide, hunt and catch viruses, and nobody steers them. It runs by itself on a LOLIN D1 mini Lite with the TFT 1.4 shield. It needs no phone or Wi-Fi.

### [Look inside and install it](https://nrico.github.io/cell-life/)

![Four screens: the pond, the inside of an alga, an infected amoeba dividing, and the population chart](images/views.png)

## Who lives in the water

| | |
|---|---|
| **Alga** (green, square) | Swims to the light by day and turns light and CO₂ into sugar and oxygen. Spare sugar leaks out and feeds the others. |
| **Amoeba** (orange) | Follows food, and heads for oxygen when it starts to suffocate. Breathes out the CO₂ the algae need. |
| **Hunter** (purple, fringed) | Chases smaller cells when it's hungry and swallows them whole. |
| **Phage** (white speck) | A virus. It takes over a cell and bursts it. Cells that fight one off pass on some of their resistance. |

Every cell has an energy budget. Sugar gives a little energy on its own and much more with oxygen, and energy pays for swimming and building protein. A cell with enough of everything divides, stage by stage, into two daughters that differ slightly from it. One that runs out digests its own parts, dies and spills what's left for the others. A day lasts about two minutes.

The screen moves between the pond, the inside of one cell and a population chart. Some visits inside a cell are a tour that names each part and says what it does.

It's a cartoon of cell biology, with simplified numbers. The relationships are real, but it isn't a scientific model.

## What you need

- **LOLIN D1 mini Lite**, a small ESP8285 board: [the maker's page](https://www.wemos.cc/en/latest/d1/d1_mini_lite.html), which has a buy link
- **LOLIN TFT 1.4 shield**, a 128 × 128 color screen that plugs onto it: [the maker's page](https://www.wemos.cc/en/latest/d1_mini_shield/tft_1_4.html), which has a buy link
- A USB cable that carries data

The regular [D1 mini](https://www.wemos.cc/en/latest/d1/d1_mini.html) has the same pins and more storage, so it should work too. Cell Life has only been tried on the Lite.

## Put it on your board

1. Plug the board into a computer. [Open the installer](https://nrico.github.io/cell-life/) in Chrome or Edge and press **Install**.
2. Choose **USB Serial** in the browser's list and press **Connect**. The install takes under a minute.
3. The pond appears.

**The web installer is new.** Cell Life itself runs on a real D1 mini Lite, but installing it from this page has only been tested against a simulated board. If it gives you trouble, please open an issue, or use PlatformIO as described below.

Installing replaces whatever is on the board now. The page checks the chip first, and asks before replacing anything it doesn't recognize.

| If this happens | Do this |
|---|---|
| The board isn't in the list | Try another cable. Your computer may also need a driver for the board's CH340 USB chip. |
| "Another program is using the board" | Close any serial monitor or other tab that's connected to it. |
| The install stopped partway | Press Try again. An unfinished install can't harm the board. |
| The screen stays white or black | Unplug it and check that every pin of the shield is seated. |

## Stir the pond

There are no buttons, but the board takes one-letter commands over USB from any serial monitor at 115200 baud.

| Key | What it does |
|---|---|
| `f` | Drop food |
| `s` | Stir the water |
| `v` | Next view |
| `n` | Follow another cell |
| `t` | Tour of the cell's parts, on or off |
| `a` | Change views by itself, on or off |
| `p` | Pause |

## Build it yourself

With [PlatformIO](https://platformio.org/install/cli) and the board plugged in:

```bash
pio run -t upload
```

The whole program is [`src/main.cpp`](src/main.cpp). `host/` builds the same program for a computer and saves its screens as pictures, which is how the ones here were made. `installer/build.py --compile` rebuilds the installer page in `docs/`.

## License

[MIT](LICENSE). The parts made by others are listed in [THIRD-PARTY.md](THIRD-PARTY.md).
