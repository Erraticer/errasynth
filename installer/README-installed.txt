ErraSynth - installed
=====================

The installer has already put everything in place. There is nothing left to
copy by hand - just restart your DAW and rescan plug-ins.

ErraSynth Sessions
------------------
The optional Sessions task adds presets with embedded MIDI to the
current user's content library. Open PRESETS and look for ErraSynth Sessions.
Existing files are kept. To add missing presets for another account or retry
an interrupted import, run Sessions\AddSessions.exe from the installation
folder as that user without administrator rights. Edit your library copies.
The installer replaces the templates on upgrade and removes them on uninstall.

The six factory effects include Tidefold and Tide Teeth. A user module with
the same name takes priority, including its panel. Back up your module folders
along with your DAW projects.

Build your own effects using MODULES > FAUST GUIDE. Copy the entire
ModuleKit folder to Documents before editing. Start with START_HERE.html.

Agent Bridge
------------
The Windows instrument installer installs or updates Agent Bridge for every format,
including VST3-only installations. Registering the skill for the current user is optional
and checked by default when you first see the task page, including on upgrades.
Clear the checkbox to skip registration. Silent installs and explicit task choices keep
their normal defaults. The skill goes in ~/.agents/skills/errasynth.
With Agent Bridge installed, open PowerShell in the installation directory and run .\AgentBridge\ErraSynthBridge.exe --skill status
or replace status with install or remove. Unchecking on upgrade leaves the previous skill in place.
Remove it from the original account before uninstalling under another account. Modified and
unmanaged skills are preserved. Restart the host if necessary. Skill selection depends on the host.
The skill uses --discover for read-only instance discovery. No PATH or MCP edits are required.

In AI, choose Chat in ErraSynth to use your own API. For a local desktop
agent choose External Agent > Copy Prompt, paste it and add your request.
This requires local command execution. Recopy when the instance restarts.
For persistent MCP setup, test the connection in the same panel. Copy the MCP configuration
and merge the errasynth server into a local stdio host, then reconnect.
Python is included. Only enable audio capture for models that can open WAV
files. The guide and optional skill are available from the same panel.
The installer leaves third-party client settings unchanged.

Where things went
-----------------
  Only selected components apply. New installs select all by default.
  Upgrades remember your choices. Clearing a component leaves its old files in place.
  If VST3 is missing, check your host's scan folders. For FL Studio, install
  for all users. Keep the whole .vst3 folder together. If both folders contain
  the same plug-in, check which version the host actually loads.

  Standalone app    this folder (ErraSynth.exe). Keep the folder together:
                    it looks for Modules\ beside itself.

  VST3 plug-in      the VST3 folder belonging to the install mode you chose:
                      installed for yourself   ->  %LOCALAPPDATA%\Programs\Common\VST3\
                      installed for all users  ->  C:\Program Files\Common Files\VST3\
                    ErraSynth.vst3 is a bundle *folder*. Leave it whole - it
                    needs its Contents\, and Contents\x86_64-win\Modules\ has
                    to stay beside the binary or the factory effects vanish.

  VST2  This release does not install or update VST2. Projects do not
        convert to VST3 automatically. Keep the old plug-in's full folder
        and scan path. Do not uninstall the old version first.

  MSVC runtime      MSVCP140.dll, VCRUNTIME140.dll and VCRUNTIME140_1.dll sit
                    beside each binary - all installed formats carry their own
                    copy. Leave them there: Windows loads them out of the
                    plug-in's own folder, which is what lets this install work
                    on a machine that has never had a Visual C++
                    redistributable. They are not junk and not leftovers.

First launch creates your content folders automatically.

  %APPDATA%\ErraSynth\      machine state: settings, logs. Nothing here is
                            worth keeping if you move to another machine.

  Documents\ErraSynth\      your content. This is the folder to back up;
                            it is the only one holding material you made.

    Presets\                your preset library. Scanned recursively, so
                            subfolders are fine and are shown as part of
                            the preset name.
    Wavetables\             wavetables.
    Modules\                your own DSP effects, one <name>.wasm plus a
                            same-named <name>.json beside it. Six factory
                            modules ship in a Modules\ folder next to the
                            plugin binary; a module of the same name here
                            takes precedence.
    Agent\skills\           plain .md files that steer the built-in AI:
                            your own skills and notes. Edit them in any
                            text editor; they take effect on the next
                            message. This folder starts empty on purpose.
    Generated\              audio the AI wrote for you. Created the first
                            time it writes any.
    Skins\                  Interface skins.

Everything the synth reads or writes for you stays inside those two trees.

Optional: SETUP > LIBRARY lets you point at your Serum 1 / Serum 2 /
Vital preset folders so the AI page can browse and import from them.

AI page (bring your own key): any OpenAI-compatible endpoint works.
Enter the endpoint / model / API key on the AI tab; keys stay on your
machine. Everything the AI changes is applied immediately.


Updating
--------
Keep the same installation scope and review the selected components and tasks.
Changing scope can leave two copies of the plug-in. Check which one your host loads.

Close your DAW first, then rescan in the host - the same as after a first
install.

An upgrade keeps your personal library. Optional tasks may add missing
presets, skins or skills. Back up your library and settings before upgrading.


Uninstalling
------------
Use Windows Settings > Apps and select the current version of ErraSynth.
Do not run old unins*.exe files left in the installation root. Their logs may
include the current standalone app, VST3 and legacy VST2. Keep the entire VST2
folder and host scan path. If the entry is missing or duplicated, check the
product, version and installation scope before proceeding.

Uninstalling removes the app and the plug-ins, and deliberately leaves
Documents\ErraSynth and %APPDATA%\ErraSynth alone - those two hold your
material, not ours. Delete them yourself if you really want them gone.


Licensing
---------
ErraSynth is free software under the GNU GPL version 3. It embeds JUCE 8
(AGPLv3) and is built on a fork of vital (GPLv3), plus the fonts and
libraries listed in licences\. See:
  licences\GPLv3.txt      ErraSynth itself
  licences\NOTICE.md      everything else, component by component
  SOURCE.md               where the source for this exact build comes from

The editor uses Lato Regular and Bold with system font fallback.
Lato and Montserrat are supplied under the SIL Open Font License 1.1.
Droid Sans Mono is supplied under the Apache License 2.0.
See licences\NOTICE.md, licences\OFL-1.1.txt and licences\Apache-2.0.txt.
These fonts are embedded in the application and plug-ins.

Distributing this folder means distributing those licences with it - leave
the licences\ folder where it is.

Select a theme from SKIN. If Mist, Porcelain or Graphite is missing, copy the missing themes from the installation Skins folder to your ErraSynth skins folder.
