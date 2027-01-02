# AI assistant in Bambu Studio

> [!NOTE]
> This is an alpha version. It works on Windows and on Ubuntu 26. It has not been tested on macOS yet.

The assistant is a panel on the right in **Prepare**, **Preview** and **Project**. It is one panel with one conversation: it goes
along when you open another of these tabs, also while an answer is on its way, and the assistant knows which tab is open. Open and close it with the
button with stars next to **Slice plate** (green while the panel is open), with `Ctrl+Alt+K`
(`Cmd+Option+K` on macOS), or with **View > Mosu Studio AI**. The app remembers the width, the chosen
provider and whether the panel was open.

## Requirements

Install at least one of the two CLIs and sign in with your own subscription:

| Provider | Sign in | Where the app looks on Windows | On Linux and macOS |
| - | - | - | - |
| Claude (Claude Code) | `claude auth login` | `%USERPROFILE%\.local\bin`, then `PATH` | `PATH`, then the usual folders |
| Codex | `codex login` with ChatGPT | the Codex app from the Store, then `PATH` | `PATH`, then the usual folders |

The usual folders on Linux and macOS include `~/.local/bin`, `/usr/local/bin`, `/usr/bin`, and the folders of npm, nvm and
Homebrew. On macOS the app also looks for the Codex app. An app that you start from the desktop does not always get the
`PATH` of your terminal.

The panel uses Microsoft Edge WebView2 on Windows, WebKitGTK on Linux and WebKit on macOS, like the other web pages in
Bambu Studio.

If the CLI is somewhere else, put its full path in `BambuStudio.conf` under `assistant`, as `claude_path` or
`codex_path`. The old file `codex-path.txt` next to the program still works too.

Keep the CLIs up to date, for example with `codex update`. An older Codex does not know every option the app passes and is
then refused with the message that this version is not supported. Codex 0.173 was too old, 0.180 works.

The assistant checks the sign-in before every question. With an API key or an external provider, nothing is sent.
Questions count towards the limits of your subscription.

## Provider, model and effort

The button at the bottom left of the input box shows who answers, and opens the choice of provider, model and effort.
Only one provider answers at a time.

When the panel opens, the app checks both CLIs without sending a question or project information. If the chosen
provider is not installed or not signed in, a card shows the reason, with buttons to check again or to continue with
the other provider. If no provider was ever chosen, the app starts with one that works. After that it never switches
by itself.

There is one conversation. After you switch, the other provider gets the conversation so far with your next question,
including answers of the previous provider and changes that were made or restored. In long conversations the oldest
messages are left out. The pencil at the top starts an empty conversation.

The clock next to it shows **earlier conversations**. They are kept on this computer only, in the folder `assistant` of the data
folder of the app, without photos. The last 50 stay, and you can delete one or all of them. When you open one again, you can read
it and continue with it; changes from back then can no longer be restored. It only goes to a provider with your next question.

When you open a saved project, the conversation about it that you used last comes back by itself. If you started a new one with the
pencil and asked something in it, that is the one that comes back, and the older ones stay under the clock. A new conversation in
which you asked nothing is not kept. Moving the project file is no problem, as long as it keeps its name. If you save under another
name, the conversation goes along with the new file. The conversation itself is never in the project file, so you do not share it
when you share the project. If you go on with the same conversation in two windows, each keeps its own version.

- **Model**: for Codex the list comes from the CLI (`codex debug models`). For Claude these are fixed names that follow
  the newest version. *Default* leaves the choice to the CLI.
- **Effort**: from low (fast) to maximum (slow, and counts more towards your limit).
- Both choices are remembered per provider. Point at an answer to see the model that was used and how long it took.
- Fable can be charged outside your subscription, so the app asks for confirmation first.

The time-out is 3 minutes, 6 minutes with high effort and 12 minutes above that.

### Usage of your subscription

The half circle at the top of the panel shows how much of your subscription is used, for the provider you chose. The outer
line and the number are for the shortest period, usually 5 hours, and the inner line is for the week. A line turns orange from
75% and red from 95%. Once the week is at 75% and fuller than the 5 hours, the number is that of the week. Click it for every limit, such as per 5 hours and per
week, and when each one starts again. The numbers come from the provider and are percentages, not tokens; use outside this
app counts too.

The app asks the CLI for them when the panel opens, when you switch provider, after each answer and when you open the list:
`/usage` of Claude Code, and `account/rateLimits/read` of the Codex app server. No model gets a question for this, nothing about
your project goes along, and the app does not read your login or the session files of the CLI. If a CLI does not give the
numbers, there is no half circle.

## What the assistant can do

| Action | Details |
| - | - |
| Change print settings | a fixed list of about 150 settings, for the project, per object, or for one part or modifier of an object; an own value can go away again |
| Different settings in a part of the volume | puts a modifier in place, such as a block or cylinder, and gives it settings of its own, such as more infill in one corner |
| Change settings between two heights | such as finer layers at a curved top; per object |
| Change filament settings | temperatures, flow, speed limit, cooling, shrinkage and price, within safe limits |
| Assign filament | to an object or part; painted surfaces keep their colour |
| Change the colour of a filament | in the project, for everything printed with it; you load that colour in the printer yourself |
| Rotate, scale, mirror, move | whole objects or parts of an object, by percent or to a size in mm |
| Align | center objects on each other or on the plate, put sides in line, or stack them; also the parts of an object |
| Distribute | the same space between objects, or between parts of an object, from left to right, front to back or bottom to top; evenly between the outermost ones, or with a space you give |
| Copy | whole objects, up to 50 copies at a time, or as many as fit on the plate; parts of an object in a row within that object |
| Print or not | leave an object on the plate without printing it, and back |
| Repair, simplify, smooth | repair a model with errors (only on Windows, with the repair service of Windows), keep a percentage of the triangles, or make it rounder with four times as many; also for one part |
| Other units | a model that was made in inches or metres gets its right size, and back |
| Holes and negative parts | take one object away from another, or make a part negative, solid, a modifier, a support blocker or a support enforcer |
| Rename | an object, or a part of it |
| Split and merge | an object of loose pieces into objects or parts, or several objects into one; also one part into its loose pieces, parts into an object of their own, or several parts into one part |
| Remove | objects, or parts of an object, negative parts and modifiers included |
| Orient and arrange automatically | with the functions of Bambu Studio; arranging applies to the current plate |
| Slice | shows time, filament and warnings, and compares with the previous time |
| Compare variants | slices the current settings and up to 4 variants, and then puts everything back; **Use this** chooses a variant |
| Switch profiles | the process profile, and filament profiles that fit the printer |
| Texts of the Project tab | the model name, the description, and the name and description of the print profile; headings, lists and bold text. Pictures and attachments you add yourself |
| Plates | move objects to another or a new plate, give every copy its own plate, add or open a plate |
| Build plate | choose a type that fits the printer |
| Cut | cut an object horizontally, from left to right or from front to back, also into more than two pieces; with or without connectors, or keep only one side |
| Support in one place | block or add support at an overhang, have support only there, and remove all blockers again; per object |
| Text | raised or engraved on a side of an object, at the best place for it or one you give, or as a name plate, with or without a hole to hang it |
| Change a text | other letters at the same place, in the same size, depth and font; for a text of the assistant and for a flat one of the text tool of Bambu Studio |
| Logo | an SVG file of your own as a relief or engraved on a side of an object, or as a plate of its own, in one filament or one per colour |
| Draw a model | the assistant designs a new object itself, such as a decoration, holder, box, figure or magnet, in one or more filaments and in parts with a name, and changes that drawing when you ask |
| Simple shapes | block, cylinder, cone, ball, hexagon, ring and eyelet, as a new object or on a side of an object, or a hole in that shape |
| Pause or filament change at a layer | at a layer number or height, and remove it again; a change is only possible if the plate otherwise uses one filament |
| Save or export | save the project, or export all objects as one STL, every object as its own STL, a generic 3MF, the sliced file or the G-code of the current plate; you choose where |

**Draw a model.** Say what you want, such as "design a flower with a hole in the back for a magnet of 5 x 5 x 2 mm", or add a
photo. The assistant describes the model as solid and hollow pieces: blocks, cylinders, balls, rings, drawn outlines,
turned profiles and text. The app makes them into one object, with a closed part for everything you would name, such as the
flower, the stem and each leaf. You can select, colour, rename or remove such a part yourself. Ask for it if you want more
parts, such as every petal. After that you can ask for changes, such as "make the petals blue and a bit larger". Parts that
you removed stay away, and names, filaments and settings of parts come along. The pieces of the drawing are saved in the project
file, so this also works after you open the project again, on another computer too. It no longer works if you moved or changed the shape of a
part, because drawing it again would undo that; click Restore or Ctrl+Z first. A drawing holds at most 80 pieces, so it suits simple and stylised models better than lifelike figures.
Look at it before you print it: the assistant can be wrong about sizes.

**Use your own logo.** Add an SVG file with the camera button or drag it into the input box, and say where it goes, such as "put this on the
front, 40 mm wide" or "make a coaster with this logo". The app reads the shapes and up to 8 colours from the file; colours that are almost the
same count as one. With several filaments the assistant chooses one per colour, and every filament becomes a part that you can select
and change. With one filament it leaves out colours, such as the background, so that the logo stays visible. A size or a place that you do not give is
chosen by the app, and the panel tells you when parts are too thin to print. The logo stays available during the conversation, until you add another one; in
a new conversation, or after you open a conversation or a project again, add the file again. The logo on the object itself is a normal part and is saved with the project.
Text in an SVG file is only read after it was converted to paths, which every drawing program can do. Embedded pictures are not read, and a gradient becomes one colour. A
PNG or JPG cannot become a relief: the assistant can only draw such a picture again, simplified.

**Work in steps.** Some things are not right in one go, such as a mug that has to hold 300 ml, or a print that has to be done within
an hour and a half. The assistant then works in steps of its own accord, but only when it has to see
the result before it can know whether it is good. An ordinary change, a question or a simple drawing takes one step. For something of which
several sizes or parts depend on each other it first gives a plan, with the sizes, the strength and how it prints. Then it draws, slices
if needed, looks at the result and improves what is not good yet. It only checks the looks of a drawing when it can see the plate. Under **Next step** you read what it is going to do. It goes on by itself, until the
goal is reached or another step no longer makes it better. Only as a brake it always stops after 20 steps. **Stop** ends it at any time; what was already done stays. **Restore** takes back the last change,
**Restore everything** all of them since your question. After Stop you can just type what it should do, such as "go on, but keep the
handle". Every step counts as a question for your subscription. For more thinking per step, choose a higher effort.

**Let the assistant see the plate.** With this option below the input box, four pictures of the current plate go along with every question and
every step: at an angle, from above, from the front and from the right. Then it can judge the shape of a drawing and not only its
numbers. The option is off until you switch it on, and it is remembered. A question with a photo of your own goes without these pictures.

While the assistant slices, Bambu Studio can ask something first. The panel tells you when it waits for your answer.

An empty conversation starts with a few buttons. **Design something** waits for your description. **Check before printing** looks for problems such as objects outside the
plate, little contact with the plate, overhangs without support and a filament that does not suit the plate. **Faster**,
**Stronger** and **Nicer** slice a few variants for that goal, so you can compare them. Nothing changes until you choose one.

**Filament settings** belong to the filament profile, so they count for every slot with that profile, and
a setting that has a value per nozzle gets the same value for all of them. The nozzle
temperature stays within the range of the filament, and the bed at most 25 °C below or 15 °C above the saved profile. The
change is not saved in the profile: you do that yourself, as after a change by hand. Bambu Studio keeps unsaved changes of
one filament profile at a time, so save or discard those before you change another one.

When you ask whether something can be printed well, the provider gets a quick measurement per object: the contact with
the plate, surfaces that stick out too far, and parts that start in mid-air. For this the app cuts the model into at most
150 slices; models of 600,000 triangles or more are skipped. The measurement is kept, and takes about a second at most per
question; what has not been measured by then follows with the next question. Supports are not included. After slicing, the
warnings of Bambu Studio are sent along too.

The places for support come from the same measurement: at most 12 overhangs per object, with their height, position, size
and what is below them (the plate or the model itself, as in a hole). From these the assistant chooses what you mean by
"the hole" or "the arm". There the app makes a normal support blocker or enforcer of Bambu Studio, in the shape of the
overhang. You see it in the object list and can change it yourself. For "only support under the arm" the app sets the
support type of that object to manual.

**Failed print.** Describe what went wrong, or add a photo with the camera button, by pasting it or by dragging it into the
input box. The assistant names the likely cause, proposes a few changes at most, and says what to do at the printer or with
the filament, such as drying it or cleaning the plate. You always confirm such changes yourself. A photo is only an aid: the
assistant can be wrong about what it sees.

**Project tab.** Ask "fill this in for people who want to print it", in any of the three tabs. The assistant writes from what it
knows about the project, such as sizes, settings and slicing results, so check whether everything is right. The app shows this page
only when there is a model name and a description. When you are editing the page yourself, save or cancel that first. If the old text
has pictures in it, the app asks before they go away. These texts are not part of the undo history of Bambu Studio: use **Restore**,
not Ctrl+Z.

**Save or export.** Ask "save the project" or "export it as STL", in any language. The app opens its own window, the same
as in the File menu, with the folder and name that Bambu Studio suggests. You choose where it goes, and Bambu Studio asks
before it replaces a file. For every object as its own STL you choose a folder; the files are named after the objects, and
a file that exists already gets a number. The assistant never gives a folder or a name. It is always the whole project:
for one object, select it and use the File menu. Saving always opens the window, also when the project already has a
file, and works under the same conditions as the menu. For a sliced file or G-code the app slices the current plate
first, which is quick when it is sliced already; together with moving objects to other plates this has to be a separate
question. After saving the panel shows the file; after an export it cannot know whether you cancelled, so it only says
that the window has closed. There is nothing to restore, because the project itself does not change. As with other
changes, a polite question such as "can I export this as 3MF?" counts as asking for it, and the window itself is where you
confirm or cancel. When the assistant comes up with saving or exporting by itself, it is a proposal first.

One instruction can contain several actions. The order is fixed: remove, choose a profile, change, cut, split or merge,
copy, orient, arrange, slice, save, export. Comparing is done separately, and so is a pause after another layer height. In a proposal you can untick every step.

Actions of an order that do not go together, such as turning an object, making a hole and turning it back, are carried out
one after the other, in the order of the assistant. Later actions can use what earlier ones added: "make three blocks, put them
in a row and group them" is one order. It stays one step to restore, and when one of the actions fails, all of them are taken back.

When the app cannot carry out an answer, for example because a piece of a drawing cannot be made, it sends your question once
more by itself, with the answer and the reason. You only see the second answer. That takes some extra time and usage.
If Bambu Studio asks a question itself, for example about spiral vase, the assistant waits for your answer and then tells
you what else Bambu Studio has changed.

Not possible on purpose: starting a print, controlling the printer, changing scripts or G-code, opening files, and saving
anywhere other than where you choose in the window of the app.

## Saved instructions

Keep a question that you ask often under a name of your own, such as "my standard for PETG". Type it in the box, click
the button with the bookmark next to the camera, give it a name and click **Save**. Later you choose it from the same list.

- Choosing an instruction only puts its text in the box. Nothing is sent until you press Send or Enter, so you can still
  change it first. It then goes as an ordinary question, with the same checks as one you typed.
- Saving under a name that already exists, also in other capitals, replaces its text. That is how you change an instruction.
- The cross removes an instruction, after you confirm it.
- You can keep 30 instructions, with a name of at most 60 characters and a text of at most 2,000.

The instructions are stored on this computer only, in `assistant_saved.json` in the settings folder of the app: a
list of objects with `name` and `text`, next to the switch of the print log. The app reads it again before every change,
so two open windows do not undo each other, and leaves out what it cannot use. A file that cannot be read at all is kept
as `assistant_saved.bad.json`. Names are compared without the difference between capitals and small letters; emoji and
punctuation count as they are.

## Print log

Keep track of what went well or wrong with a print. Open the log with the button with the sheet at the top of the panel,
choose **It went well** or **Something went wrong**, add a short note if you like, and click **Add to the log**. The app
records the printer, the plate type, the process profile, the filaments that the plate uses with their colour and
temperatures, the main print settings and the settings you changed in the profile, as the project has them at that
moment. After slicing these are the filaments in the slicing result of the current plate, before that those of the parts
on that plate, with painted colours and the filaments of the support. The name of the project is kept too, so that you
recognise the print.

The log is a list under the form, newest first. The cross removes one entry and **Clear the log** removes all of them,
both after you confirm it. The log keeps the newest 200 entries.

It is stored on this computer only, in `assistant_print_log.json` in the settings folder of the app. The app checks it
when it starts and leaves out what it cannot use. A file that cannot be read at all, for example after editing it by
hand, is kept as `assistant_print_log.bad.json` and the log starts empty; the log says so.

**What the provider gets.** Only while **Let the assistant use this log** is on (it is on unless you switch it off), and
only with a question you send: at most the 10 newest entries for the same printer model with at least one filament
that a new entry would hold now. Filaments count as the same when their profile name before the `@` is equal, so
`Bambu PLA Basic @BBL A1` matches `Bambu PLA Basic @BBL X1C`. A printer profile without a model, such as one you made
yourself, only matches entries of a profile with the same name. These entries go without the project name: date, outcome,
your note, printer, plate type, process profile, filaments and settings; the settings of filaments that do not match are
left out. Together they take at most about 16 KB, and they only use the room that the project leaves in a request, so with
a very large project the oldest stay behind, or all of them. The line under the input box says when entries go along.
The provider is told that the notes are data, not instructions. Switching the log off does not remove what the
conversation already contains.

## What is shared

Only after Send or Enter, and only with the chosen provider: your question, the current conversation and model data (names,
sizes, positions, selection, filaments with their name, colour, settings and price, printer and process profile, print settings, names of
available profiles, pauses, the pieces of models that the assistant drew, also when they come from the project file you opened, a measurement of overhangs and bed contact, and slicing statistics with warnings), and
the matching entries of the print log if you allow that. No mesh files.

The texts of the Project tab go along with a question you ask in that tab. In the other tabs only whether they are filled in goes along.
Pictures and attachments of the Project tab never do.

Entries of the print log go along only as described under [Print log](#print-log).

Saved instructions stay on this computer. Only the one you choose and send is shared, as your question.

When an answer cannot be carried out, the same question goes to the same provider once more, with that answer, the reason and the
photo if there was one.

When the assistant works in steps, every step sends the same kinds of data again, with the project as it has become. Stop ends that,
and so does choosing the other provider: that one only gets something after your next question. The texts of the Project tab go along with
every step if you asked the question there, also if you look at another tab in the meantime.

Pictures of the plate only go along if you switched on **Let the assistant see the plate**. They show the objects on the current plate and
nothing else of the screen, and they are not kept.

Of a logo, the provider gets a picture with your question, and with every question of that conversation its file name, colours and
proportions. The SVG file itself stays on this computer.

A photo is only sent if you add it yourself, and only with that one question. The panel makes it smaller first and turns it
into a new JPEG, so its location and camera details are left out. Later questions, also to the other provider, only mention
that there was a photo.

The conversation can contain answers of the other provider. Switching provider stops a running question. Opening another
project starts a new conversation and clears the proposal.

For the [usage of your subscription](#usage-of-your-subscription), the app also contacts the chosen provider without a question. Nothing about your project is sent for
that.

## Safety

- The provider only delivers text and proposed actions. The app checks these against the open project and lets Bambu Studio
  carry them out. Unknown actions, settings, values, objects and filaments are refused.
- When you ask for a change, it is carried out at once, in every language. **Restore** undoes it, including print settings,
  profiles and pauses. Comparing changes nothing.
- You only confirm what the assistant proposes by itself, what follows from an example button or a photo, a change that loses
  work such as painting, saving, exporting or another profile in a question with an SVG file, and a change while another window of Bambu Studio is open.
- The provider decides whether your question asks for a change. A text in a project could try to mislead it, so look at what was
  carried out: the panel always shows it. Nothing the assistant can do leaves the project: it cannot print or save.
- Codex adds the names of your own skills, and the text of a global `AGENTS.md` if you have one, to what it sends itself. They cannot do anything here.
- Claude gets no tools, MCP servers or user settings. For Codex the shell, apps, plugins, browser, subagents and web search
  are switched off, and the sandbox stays read-only.
- The process gets a fixed list of environment variables, so no API keys or tokens of other programs. Proxy settings are
  passed on, because the CLI needs them.
- The panel is a local page that only shows things and passes on clicks. Names and answers are inserted as text, never as
  HTML. The app checks every click again before anything is changed.
- Temporary files are in a folder of their own, which is removed after every answer, error and cancellation.

## Languages

The panel follows the language of Bambu Studio and is translated into all languages that Bambu Studio offers. The provider
answers in the language of your question. Like the other texts of Bambu Studio, the texts are in the code in English, and
per language in `bbl/i18n/<language>/BambuStudio_<language>.po` and `resources/i18n/<language>/BambuStudio.mo`.

For a new or changed text:

1. In C++ use `_L("English text")`, and in the code without wxWidgets `assistant_text("English text")`. A text of the web
   page is also in `page_texts()` in `AssistantPanel.hpp`; only then does the page get the translation.
2. Add the text to `BambuStudio.pot` and to the `.po` files, and make the `.mo` files again. Keep places such as `%s` and
   `%d` in the same order. Without a translation the panel shows the English text.

The translations in languages other than Dutch and English have not been checked by native speakers yet.

## Code

| File in `src/slic3r/GUI` | Contents |
| - | - |
| `AssistantProvider.hpp` | interface, JSON contract and normalisation |
| `AssistantProcess.hpp` | starting a program and stopping it together with everything it started, per system |
| `AssistantCli.hpp` | call, environment, time-out and temporary files |
| `AssistantProviders.hpp` | adapters for Claude and Codex, and the list of providers |
| `../../../resources/web/assistant/index.html` | what the panel shows (WebView2 or WebKit), without network access |
| `AssistantHistory.hpp` | earlier conversations on this computer |
| `AssistantProject.hpp` | the project data, checking proposals and carrying out changes |
| `AssistantPanel.hpp` | the panel, the conversation, the queue (orient, arrange, slice) and restoring |
| `AssistantSaved.hpp` | saved instructions: checking, keeping and removing them |
| `AssistantLog.hpp` | the print log: checking entries, keeping at most 200, and choosing what a provider gets |

A new provider needs an adapter (with `models()`) and a line in `assistant_providers()`.

## Testing

Build the target `assistant_provider_tests` with `SLIC3R_BUILD_TESTS=ON`. The tests use a fake CLI, without an account or
network. `assistant_provider_tests [live]` asks both providers a real question.

In the app, with a copy of a project and a separate `--datadir`:

1. Ask both providers a question about the selection.
2. Give an instruction to remove a part by name. This happens at once; click Restore.
   Ask "Which two parts can I best remove? Propose them." Cancel first. Ask again, change the selection and check that the
   proposal expires. Ask once more, untick a part, confirm and click Restore.
   Do this with a painted model in several colours, and click in the 3D view before you click Restore.
3. Ask to remove all parts. This must be refused.
   Add two cylinders, ask to center them, to make the small one 12 mm wide, to take it away from the large one, to change
   the size of the hole and to remove it again. Click Restore after each. Open the conversation again under the clock.
   With a model in several colours, also ask to remove a part by colour, and check the colour dots.
4. Mention a code word, switch provider and ask for it. Switch back again.
5. Switch provider and open another project while a question is running.
6. Give one instruction to change a setting and to rotate, copy, arrange and slice the object.
   Click Restore in Preview and check the model and the settings. Then ask "How do I make this print stronger?", untick a
   step and carry out the rest.
7. Ask "Which is faster: layer height 0.16 or 0.24?". Check that the settings are put back afterwards, choose a variant with
   **Use this** and click Restore. With a large model, press Stop halfway.
8. Switch the filament and process profile while you have a changed setting of your own, and click Restore. Add a pause at a
   height, slice and check the layer slider in Preview. Ask to make a filament green, and click Restore.
9. Open a model with a hole and a part that sticks out, switch support on and ask "No support in the hole". Slice and check
   that there is no support there, but that there is elsewhere. Click Restore. Then ask "Only support under the arm".
10. Add a photo of a failed print and ask both providers what went wrong. Cancel the proposal and ask a follow-up question:
    the photo is not sent again. Also press Stop once and check that the question and the photo come back.
11. Choose another model and effort for each provider, restart and check that the choice is remembered.
12. Save a question under a name. Empty the box and choose it: it appears in the box and nothing is sent. Send it with Enter.
    Save another text under the same name in capitals and check that it replaces the first one. Remove it, restart and check
    the list.
13. Slice, open the print log and add an entry that went wrong, with a note, and one that went well. Ask a question and
    check that the line under the input box mentions the log and that the answer can use it. Switch the log off and ask
    again. Remove an entry, clear the log, restart and check the log and the switch.
14. Ask "save the project": the save window of the app opens. Cancel it and check that the panel says so, then save. Ask
    "export the G-code" on a plate that is not sliced: it slices first and opens the G-code window. Ask "how do I export
    the G-code?" and check that it only explains and opens no window.
15. Ask a question in Prepare and open Project while the answer is on its way: the panel and the conversation go along. Ask it to
    fill in the page, check all four texts and click Restore. Ask the same in Prepare: the Project tab opens by itself. Click Edit
    on the page and ask for another text: it says that you have to save or cancel first. Save the project, open it again and
    check the texts.
16. Switch on Let the assistant see the plate and ask for a mug of 300 ml with a handle: first a plan, then a drawing, then a check, without
    a click in between. Ask for a shorter print time and press Stop after the first change: nothing more happens. Ask for two small
    improvements one after the other and click Restore everything. Do the same with the option switched off.
17. Draw a flower, save the project, close the app, move the file and open it: the conversation is back. Ask for larger petals.
    Start a new conversation, ask something and open the project again: now the new one is back. Save with the panel closed, open
    the project again and ask for another change of the flower. Start a new project: the conversation is empty.

## Limits

- Objects with cut connectors can only be rotated, moved and given settings. Parts cannot be removed from an object with
  several copies (instances).
- Cuts are always straight, along one of the three axes, and only for objects with a single copy. The pieces lie next to each
  other afterwards. Connectors are possible with one cut at a time, and only where there is room; the app chooses their place
  and thickness. Cutting uses the cut tool of Bambu Studio. If the model is painted, the app asks for confirmation first.
- Support in one place cannot be combined with rotating, scaling or orienting the same object in one instruction. The app only
  knows the overhangs it has measured; it does not see or change painted support.
- A rotated object can sometimes only be scaled by the same amount in all directions.
- Nothing can be changed during slicing, or while a tool with its own undo history is open. A proposal then stays as it is.
  From Preview the app switches to Prepare by itself when needed.
- Restore takes back the last instruction, and after that the one before it, up to the start of the conversation. After a
  change of your own to the model you first undo that one, with Ctrl+Z, unless the instruction was only about settings. Selecting, saving and slicing do not count as a
  change. A setting that you change yourself afterwards stays as it is.
- If you change something during a comparison, open another plate or close the panel, the comparison stops. Your change stays.
  It also stops when you save, export or print, so that the settings it tries out do not end up there. Slice again to export
  or print the sliced plate.
- Removing, renaming, assigning a filament and support can be about one part. Everything else changes the whole object; split it
  first, or change the part by hand.
- A text goes on a surface that is flat or only slightly curved, and is one line in a font of the app. It becomes an ordinary
  part: to change the words, remove it and add another one. Engraving needs enough material behind it.
- Layer heights stay within what the nozzle can print, and the bed within the limit of the printer.
- Slicing, arranging and comparing apply to the current plate, even if the button is set to **Slice all**.
- If a plate has its own build plate type, the assistant changes that one. A plate's own print sequence or spiral vase is
  yours to change.
- One layer has room for one pause or filament change. Opening another plate and adding a pause there takes two questions.
- Stop cancels what had not started yet. Bambu Studio still finishes what it had already started.
- If the app crashes during a question, the CLI can keep running on macOS until it has its answer. On Windows and Linux it
  stops as well.
- `Ctrl+W` (reset window layout) closes the panel. `Ctrl+Alt+K` opens it again.
