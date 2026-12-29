<p align="center"><img src="resources/images/BambuStudio_192px.png" width="120" alt="Moso Studio AI logo"></p>

# Moso Studio AI

Moso Studio AI is a modified version of [Bambu Studio](https://github.com/bambulab/BambuStudio) with an AI assistant next to the 3D view. Ask a question about your project or tell the assistant what to change. It uses your own Claude or Codex command line tool.

> [!IMPORTANT]
> This is an independent project. It is not made, supported or endorsed by Bambu Lab, Anthropic or OpenAI.

![The assistant next to the 3D view](doc/images/assistant.png)

## What the assistant can do

- **Change print settings**, for the whole project or for one object.
- **Edit the plate:** move, rotate, scale, copy, remove, orient and arrange objects, and assign filaments.
- **Compare:** slice several variants and show the difference in time and filament.
- **Cut** an object into pieces, with or without connectors.
- **Place support** only where you want it, or block it there.
- **Help with a failed print**, from a description or a photo.
- **Add a pause or a filament change** at a layer or height.

A clear instruction is carried out at once, and you can undo it with **Restore**. In case of doubt the assistant shows a proposal first. The panel is available in all languages of Bambu Studio.

The assistant cannot start a print, control the printer, change G-code or open files. It can make mistakes, so check the result before you print.

## Status

| System | State |
| - | - |
| Windows | Works |
| Linux | The code is there, but it has not been tested yet |
| macOS | The assistant is not included |

There are no ready-made downloads yet, so you have to [build the app yourself](#build).

## Use the assistant

1. Install at least one of the two tools and sign in with your own account:
   - Claude Code: `claude auth login`
   - Codex: `codex login`, with ChatGPT
2. Open the panel with the button with stars at the top of the window, with `Ctrl+Alt+K`, or with **Help > AI assistant**.
3. Choose Claude or Codex at the bottom of the panel, and ask your question.

Questions count towards the limits of your subscription. The assistant does not use API keys. The terms of Anthropic and OpenAI apply to your use of their tools.

## Privacy

Nothing about your project is sent until you send a question. The provider you chose then gets your question, the conversation and details of the project, such as names, sizes, settings and slicing results, but no mesh files. A photo is only sent when you add it yourself. It is made smaller first, and its location and camera details are removed.

The full list is in the [documentation of the assistant](doc/AI-assistent.md) (in Dutch).

## Build

Get the code of this version:

```
git clone --branch moso-studio-ai https://github.com/Vincentdevreede/BambuStudio.git
```

Then follow the guide of Bambu Studio for your system:

- [Windows](https://github.com/bambulab/BambuStudio/wiki/Windows-Compile-Guide)
- [Linux](https://github.com/bambulab/BambuStudio/wiki/Linux-Compile-Guide), or use `BuildLinux.sh` (`./BuildLinux.sh -h` explains the options)
- [macOS](https://github.com/bambulab/BambuStudio/wiki/Mac-Compile-Guide), without the assistant

## Differences from Bambu Studio

- The app has its own settings folder, so you can use it next to Bambu Studio.
- It does not offer updates of Bambu Studio. Printer profiles are still updated.
- Project files and G-code keep the internal name `BambuStudio`, so you can exchange them with Bambu Studio.

Please do not report problems with Moso Studio AI to Bambu Lab. For everything else the app can do, see the [Bambu Studio wiki](https://github.com/bambulab/BambuStudio/wiki).

## License

Moso Studio AI is licensed under the [GNU Affero General Public License, version 3](LICENSE), like the software it is based on:

- [Bambu Studio](https://github.com/bambulab/BambuStudio) by Bambu Lab, based on PrusaSlicer.
- [PrusaSlicer](https://github.com/prusa3d/PrusaSlicer) by Prusa Research, based on Slic3r.
- [Slic3r](https://github.com/Slic3r/Slic3r) by Alessandro Ranellucci and the RepRap community.

If you share this software or a modified version of it, or let others use a modified version over a network, you must make its source code available under the same license.

The Bambu networking plugin is based on non-free libraries. It is optional and adds network functions. Without it you can still print from an SD card after slicing.
