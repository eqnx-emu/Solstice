<div align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="branding/solstice_logo_dark.png">
    <img alt="Solstice" src="branding/solstice_logo_light.png" width="420">
  </picture>
  <h4 align="center">A Windows-focused fork of <a href="https://github.com/LizardByte/Sunshine">Sunshine</a>, tuned for streaming to a Nintendo Switch.</h4>
</div>

<div align="center">
  <a href="https://github.com/eqnx-emu/Solstice/releases/latest"><img src="https://img.shields.io/github/v/release/eqnx-emu/Solstice.svg?style=for-the-badge&logo=github&label=release" alt="Latest release"></a>
  <a href="https://github.com/eqnx-emu/Solstice/actions/workflows/fork-windows.yml"><img src="https://img.shields.io/github/actions/workflow/status/eqnx-emu/Solstice/fork-windows.yml.svg?branch=master&label=windows%20build&logo=github&style=for-the-badge" alt="Windows build"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-blue.svg?style=for-the-badge" alt="License GPL-3.0"></a>
</div>

## ℹ️ About

Solstice is a personal fork of [Sunshine](https://github.com/LizardByte/Sunshine), the self-hosted game stream host
for Moonlight. It keeps everything Sunshine does and adds features aimed at one setup: a Windows PC with an NVIDIA GPU
streaming to [Equinox](https://github.com/eqnx-emu/Equinox), its companion client for the Nintendo Switch.
The logos are a pair: "SO" here, "EQ" there.

It follows upstream Sunshine and is not affiliated with or endorsed by LizardByte. For everything that is not listed
below, the [Sunshine documentation](https://docs.lizardbyte.dev/projects/sunshine) applies.

## ✨ What's different

### 🎮 Switch controller emulation

* The PC can see a **Switch 2 Pro Controller** instead of an Xbox controller, so Steam and games show Nintendo buttons.
* Uses [libVIIPER](https://github.com/Alia5/VIIPER) on top of the Microsoft-signed
  [usbip-win2](https://github.com/vadimgrn/usbip-win2) driver: no test signing and no Secure Boot changes.
* Buttons map by position, analog sticks, motion (gyro and accelerometer) and HD rumble are forwarded.
* Falls back to ViGEmBus automatically if VIIPER is unavailable.

### 🕹️ Gamepad type per game

* Each application can choose its emulated gamepad: global setting, automatic, Switch, Xbox 360 or DualShock 4.
* With the global setting on `auto`, the client decides: the **Switch** layout in Equinox or Moonlight-Switch gets a
  Switch controller, the Xbox layouts get an Xbox 360 controller.

### 🖥️ Streaming

* The NVIDIA driver frame rate limiter is capped to the stream's FPS while streaming, and restored afterwards.
* Optionally, the NVIDIA driver's Low Latency Mode is set to On while streaming, and restored afterwards. Solstice
  recognizes its own change by the value (1 pre-rendered frame), so setting that same value by hand during a stream
  is undone too.
* Display modes are kept across display power-off, and transient display loss no longer ends the stream.

### 🖥️ Virtual display

* Optionally streams a dedicated virtual monitor at the exact resolution and refresh rate the client asked for, using the
  bundled [SudoVDA](https://github.com/SudoMaker/SudoVDA) driver (installed by the Windows installer). Off by default;
  falls back to the physical display if the driver is missing.
* The installer adds the driver certificate (`sudovda.cer`) to the machine Root and TrustedPublisher stores.
  Uninstall removes only what Solstice installed: its own device node, and the certificate only from stores it was
  not already in and only when no SudoVDA device node is left (for example one from Apollo). `docs/legal.md` has the
  details and the manual removal commands.

### 🌐 Web UI

* Redesigned screens, with applications shown as a cover grid.
* One click finds missing covers for every application.
* Update checks point to Solstice releases, so the UI never offers an upstream build that would drop these features.

## 📦 Install

1. Install [usbip-win2](https://github.com/vadimgrn/usbip-win2/releases) (needed only for Switch controller emulation)
   and reboot if asked.
2. Download `Sunshine-<version>-Windows-AMD64-installer.msi` from the
   [latest release](https://github.com/eqnx-emu/Solstice/releases/latest) and install it.
   `libVIIPER.dll` is bundled.
3. In the web UI, go to **Configuration → Input** and set:
   * **Gamepad driver**: `viiper`
   * **Emulated gamepad type**: `auto`
4. On the Switch, use [Equinox](https://github.com/eqnx-emu/Equinox) (or Moonlight-Switch 1.5.3 or newer) and pick
   the **Switch** key mapping layout.

> [!TIP]
> If Solstice was installed over a winget-managed Sunshine, run `winget pin add --id LizardByte.Sunshine --blocking`
> so `winget upgrade` does not replace it with upstream Sunshine.

## 🔧 Configuration

| Option                          | Where                       | Values                                    |
|---------------------------------|-----------------------------|-------------------------------------------|
| `gamepad_driver`                | `sunshine.conf`             | `viiper` enables Switch controller emulation |
| `gamepad`                       | `sunshine.conf`             | `auto`, `switch`, `x360`, `ds4`           |
| `nvenc_frame_limiter`           | `sunshine.conf`             | `enabled` caps the NVIDIA frame limiter to the stream FPS |
| `nvenc_low_latency`             | `sunshine.conf`             | `enabled` sets NVIDIA Low Latency Mode to On while streaming |
| `gamepad` (per app)             | `apps.json` / Applications  | empty (global), `auto`, `switch`, `x360`, `ds4` |

## 🛠️ Building

Releases are built by the [Windows workflow](.github/workflows/fork-windows.yml) on every push to `master`. To build
locally, follow the [Sunshine build guide](docs/building.md)
with MSYS2 UCRT64, and pass `-DSUNSHINE_VIIPER_DLL=<path to libVIIPER.dll>` to bundle libVIIPER in the package.

Every pull request to `master` runs the same workflow as a check: build, host tests, web tests, and the installer and
portable zip as a run artifact kept for 7 days. Download it instead of building locally:

```sh
gh run list -R eqnx-emu/Solstice -w fork-windows.yml -b <branch> -L 1
gh run download <run-id> -R eqnx-emu/Solstice -n sunshine-windows-amd64 -D <folder>
```

To keep local builds short:

* Install ccache (`pacman -S mingw-w64-ucrt-x86_64-ccache`). CMake uses it, or sccache, automatically when it is on
  the `PATH`. Turn that off with `-DSUNSHINE_USE_COMPILER_CACHE=OFF`.
* Without a compiler cache, the standard library and Boost.Log headers are precompiled. With one, they are not by
  default, because GCC writes a different precompiled header on every build and the cache would miss every source.
  Choose with `-DSUNSHINE_USE_PRECOMPILED_HEADERS=ON` or `OFF`.
* Boost comes from MSYS2 (`mingw-w64-ucrt-x86_64-boost`, 1.89 or newer). Without it, CMake downloads and builds Boost
  from source, which takes much longer.
* `test_sunshine` compiles every source again with `SUNSHINE_TESTS`. Build only the app with `ninja -C <build dir>
  sunshine`, or configure with `-DBUILD_TESTS=OFF`, when you do not need the tests.
* Ninja already runs one job per core plus two. Lower it with `ninja -j <n>` to keep the machine usable.

The logo and every icon (app, tray states, web UI, macOS, store art) are generated by
[`art/logo/render_logo.py`](art/logo/render_logo.py). To change them, edit it and run `python art/logo/render_logo.py`
(needs Pillow and fonttools).

## 🙏 Credits

Solstice exists thanks to the work of others:

* **[Sunshine](https://github.com/LizardByte/Sunshine)** by [LizardByte](https://github.com/LizardByte) and its
  contributors: the streaming host this fork is built on. Please support the original project.
* **[VIIPER](https://github.com/Alia5/VIIPER)** by Alia5: the virtual USB device library behind Switch controller
  emulation.
* **[usbip-win2](https://github.com/vadimgrn/usbip-win2)**: the signed USB/IP driver that makes the virtual
  controller visible to Windows.
* **[ViGEmBus](https://github.com/nefarius/ViGEmBus)** by Nefarius: the Xbox and DualShock 4 fallback.
* **[Moonlight](https://moonlight-stream.org)** and **[Moonlight-Switch](https://github.com/XITRIX/Moonlight-Switch)**
  by XITRIX: the clients on the other end, and the base of [Equinox](https://github.com/eqnx-emu/Equinox).
* **[Big Shoulders](https://github.com/xotypeco/big_shoulders)**: the typeface of the Solstice logo, under the
  [SIL Open Font License](art/logo/big_shoulders_OFL.txt).

## 📄 License

Solstice is licensed under the [GNU General Public License v3.0](LICENSE), the same license as Sunshine. Third-party
notices are listed in [NOTICE](NOTICE).
