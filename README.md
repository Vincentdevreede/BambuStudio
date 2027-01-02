<p align="center"><img src="resources/images/BambuStudio_192px.png" width="120" alt="Mosu Studio AI logo"></p>

# Mosu Studio AI

Mosu Studio AI is a modified version of [Bambu Studio](https://github.com/bambulab/BambuStudio) with an AI assistant next to the 3D view. Ask a question about your project or tell the assistant what to change. It uses your own Claude or Codex command line tool.

> [!WARNING]
> **Alpha version.** Things can still go wrong, so keep a copy of your projects.

> [!IMPORTANT]
> This is an independent project. It is not made, supported or endorsed by Bambu Lab, Anthropic or OpenAI.

![The assistant next to the 3D view, after it designed a daisy magnet](doc/images/assistant.png)

## What the assistant can do

- **Check a project before you print it**, and propose fixes for real problems.
- **Change print settings**, for the whole project, for one object or one part of it, or only between two heights.
- **Change filament settings** such as the temperature, within the limits of the filament.
- **Change the color of a filament** in the project, for everything that is printed with it.
- **Edit the plate:** move, rotate, scale, mirror, align, distribute, copy, rename, remove, orient and arrange objects, fill the plate with copies, leave an object out of the print, and assign filaments. Also one part of an object, a size in mm, or a hole made by taking one object away from another.
- **Compare:** slice several variants and show the difference in time and filament, for example to print faster, stronger or nicer.
- **Cut** an object into pieces, with or without connectors, **split** it into its loose parts, or **merge** objects.
- **Repair a model**, simplify it, make it smoother, or give a model in inches its right size. Repairing only works on Windows.
- **Draw a model:** describe what you want, such as a flower with a hole for a magnet, a phone stand or a key ring. The assistant draws it in one or more filaments, and changes it when you ask. A drawing has separate parts with a name, such as the stem and each leaf, so you can select, color or remove them yourself.
- **Work towards a goal**, such as a mug of 300 ml or a print within an hour and a half. The assistant makes a plan, carries it out, looks at the result and improves it, until it is good. It tells you every step, and you can stop it at any time.
- **Look at the result**, if you allow it: pictures of the plate then go along, so the assistant can judge the shape.
- **Add text and simple shapes:** a name on a side of an object, a name plate, a hole, or an eyelet to hang it. You can also change the text later.
- **Put your own logo on a model:** add an SVG file, and the assistant puts it on a side of an object, raised or engraved, or makes a name plate or a coaster with it. In one filament, or one per color.
- **Place support** only where you want it, or block it there.
- **Help with a failed print**, from a description or a photo.
- **Add a pause or a filament change** at a layer or height.
- **Save your own instructions**, such as your standard for PETG, and choose them from the panel later.
- **Keep a print log** of what went well or wrong per printer and filament. The assistant can take it into account.
- **See how much of your subscription is used**, per 5 hours and per week, for the provider you chose.
- **Describe your project:** write the name, the description and the text about the print profile in the **Project** tab, for people who want to print it.
- **Save or export** the project, as STL, 3MF, sliced file or G-code. You always choose where in the usual window.

The panel and the conversation go along between **Prepare**, **Preview** and **Project**, and the assistant knows which of them is open. When you open a saved project again, its last conversation comes back, and you can still change what the assistant drew.

A clear instruction is carried out at once, and you can undo it with **Restore**. In case of doubt the assistant shows a proposal first. The panel is available in all languages of Bambu Studio.

The assistant cannot start a print, control the printer, change G-code, or open files. It can make mistakes, so check the result before you print.

## Status

Mosu Studio AI is in **alpha**.

| System | State |
| - | - |
| Windows | Alpha, tested |
| Linux | Alpha, tested on Ubuntu 26 with Claude and Codex |
| macOS | Alpha, not tested yet. We do not know if it works |

Do you use macOS or another version of Linux? Then it helps a lot if you try it and tell us what works and what does not. Use the latest version of Claude Code or Codex.

There are no ready-made downloads yet, so you have to [build the app yourself](#build).

## Print

Bambu Lab only accepts some print commands from software that it signed itself. Mosu Studio AI is not, so a printer can refuse a print that you start directly from this app. Slice in Mosu Studio AI, and print in one of these ways:

| Way | How | Works on |
| - | - | - |
| Bambu Connect | Choose **Print with Bambu Connect** in the menu of the print button. This [small program by Bambu Lab](https://wiki.bambulab.com/en/software/bambu-connect) opens with your sliced plate | Windows, macOS |
| Bambu Studio | Choose **Print with Bambu Studio** in the same menu. The official version opens with your sliced plate | Windows, macOS, Linux |
| SD card or USB drive | Choose **Export plate sliced file**, and start the print on the printer | All systems |

The menu always shows the options for your system, also if the program is not installed yet. The app remembers what you choose there. Until then it takes Bambu Connect if it is installed, otherwise Bambu Studio, and if neither is installed its own **Print plate**. That last one is for example for a printer in LAN mode with Developer Mode on.

In Bambu Connect and Bambu Studio you choose the printer and start the print there.

The hand-over is new. So far it has only been tested on Windows and Linux, with Bambu Studio.

## Use the assistant

1. Install at least one of the two tools and sign in with your own account:
   - Claude Code: `claude auth login`
   - Codex: `codex login`, with ChatGPT
2. Open the panel with the button with stars at the top of the window, with `Ctrl+Alt+K` (`Cmd+Option+K` on macOS), or with **View > Mosu Studio AI**.
3. Choose Claude or Codex at the bottom of the panel, and ask your question.

Questions count towards the limits of your subscription. The assistant does not use API keys. The terms of Anthropic and OpenAI apply to your use of their tools.

## Privacy

Nothing about your project is sent until you send a question. The provider you chose then gets your question, the conversation and details of the project, such as names, sizes, settings and slicing results, but no mesh files. If you ask it in the **Project** tab, the texts of that tab go along too. Saved instructions stay on your computer. The print log stays on your computer; only its entries for the printer and filaments of the project go along, and you can switch that off. Pictures of the plate only go along if you switch that on. When the assistant works in steps, every step sends the project as it is then. A photo is only sent when you add it yourself. It is made smaller first, and its location and camera details are removed.

The full list is in the [documentation of the assistant](doc/AI-assistant.md).

## Build

Get the code of this version:

```
git clone https://github.com/Vincentdevreede/MosuStudioAI.git
```

Then follow the guide of Bambu Studio for your system:

- [Windows](https://github.com/bambulab/BambuStudio/wiki/Windows-Compile-Guide)
- [Linux](https://github.com/bambulab/BambuStudio/wiki/Linux-Compile-Guide), or use `BuildLinux.sh` (`./BuildLinux.sh -h` explains the options)
- [macOS](https://github.com/bambulab/BambuStudio/wiki/Mac-Compile-Guide), not tested with this version yet

## Differences from Bambu Studio

- The app has its own settings folder, so you can use it next to Bambu Studio.
- It does not offer updates of Bambu Studio. Printer profiles are still updated.
- Project files and G-code keep the internal name `BambuStudio`, so you can exchange them with Bambu Studio.

Please do not report problems with Mosu Studio AI to Bambu Lab. For everything else the app can do, see the [Bambu Studio wiki](https://github.com/bambulab/BambuStudio/wiki).

## License

Mosu Studio AI is licensed under the [GNU Affero General Public License, version 3](LICENSE), like the software it is based on:

- [Bambu Studio](https://github.com/bambulab/BambuStudio) by Bambu Lab, based on PrusaSlicer.
- [PrusaSlicer](https://github.com/prusa3d/PrusaSlicer) by Prusa Research, based on Slic3r.
- [Slic3r](https://github.com/Slic3r/Slic3r) by Alessandro Ranellucci and the RepRap community.

If you share this software or a modified version of it, or let others use a modified version over a network, you must make its source code available under the same license.

The Bambu networking plugin is based on non-free libraries. It is optional and adds network functions. Without it you can still [print in other ways](#print).
