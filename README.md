![Talking Parrot running on Windows](docs/screenshot.png)

# Creative Labs Talking Parrot (windows port)

[Try it out in the browser](https://rommix0.github.io/parrot/)

A native Windows port of **Creative Labs Talking Parrot**, the 1989–91 Sound Blaster demo: an animated parrot that squawks its own phrases and repeats whatever you say into the mic in a sped-up parrot voice.

It's rewritten in plain C on Win32 (GDI for drawing, winmm for audio). The program logic comes from reverse engineering the original `PARROT.EXE` and `VOICE.DRV`, so it follows the same rules, sample rates and odds. The original EGA pictures (in CGA colours) and voice banks are built into each `.exe`.

Ported by Anthony C. Bartman with the assistance of Claude Opus 5.5.

| Build            | Voice bank                       |
| ---------------- | -------------------------------- |
| `Parrot1990.exe` | v1.23 (1990)                     |
| `Parrot1991.exe` | v1.26 (1991), re-recorded voices |

## Use

| Key           | Action                                               |
| ------------- | ---------------------------------------------------- |
| `1` – `0`     | Say one of the parrot's phrases                      |
| any other key | Random squawk                                        |
| `Up` / `Down` | Mic trigger level (140–230); lower is more sensitive |
| `Esc`         | Say goodbye and quit                                 |

Speak and pause: the parrot records until about half a second of quiet, then plays you back faster and higher. It listens on the Windows default recording device. If nobody does anything for a few seconds, it chatters on its own.

## Build

Needs MinGW (`gcc`, `windres`) on `PATH`:

```bat
build.bat
```

### Browser (WebAssembly)

[Try it in your browser](https://rommix0.github.io/parrot/). The same `parrot.c` builds with Emscripten; `web/index.html` draws to a canvas and plays and records with Web Audio. Both voice banks are built in and the page picks one. Needs `emcc` on `PATH` (run `emsdk_env.bat`):

```bat
build_web.bat [output folder]
```

It writes `index.html`, `parrot.js` and `parrot.wasm` to `dist\web` by default. The page expects the site's `../assets/site.css`.

## Data

The files in `data/` come from the original Creative Talking Parrot disks (© Creative Technology Ltd) and are included for preservation:

- `pictures/PARROT.E0`–`E3`: 320×200 16-colour PCX frames (beak closed, half open, open, blink)
- `1990/`, `1991/PARROTV.VCB`: voice banks. Each is `"VC"`, a clip count, one 16-bit length per clip, then raw 8-bit unsigned PCM played at 12 kHz.
