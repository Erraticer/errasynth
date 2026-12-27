ErraSynth FX - installed
========================

The installer has already put everything in place. There is nothing left to
copy by hand - just restart your DAW and rescan plug-ins.

Build your own effects using MODULES > FAUST GUIDE. Copy the entire
ModuleKit folder to Documents before editing. Start with START_HERE.html.

This is the effect, not the synth. ErraSynth (the synthesizer) is a separate
product with its own installer and its own entry in Add/Remove Programs.
Installing or removing either one leaves the other completely alone.

Where things went
-----------------
  Only selected components apply. New installs select all by default.
  Upgrades remember your choices. Clearing a component leaves its old files in place.
  If VST3 is missing, check your host's scan folders. For FL Studio, install
  for all users. Keep the whole .vst3 folder together. If both folders contain
  the same plug-in, check which version the host actually loads.

  Standalone app    this folder (ErraSynth FX.exe). Keep the folder together:
                    it looks for Modules\ and mascots\ beside itself.

  VST3 plug-in      the VST3 folder belonging to the install mode you chose:
                      installed for yourself   ->  %LOCALAPPDATA%\Programs\Common\VST3\
                      installed for all users  ->  C:\Program Files\Common Files\VST3\
                    "ErraSynth FX.vst3" is a bundle *folder*. Leave it whole -
                    it needs its Contents\, and Contents\x86_64-win\Modules\ has
                    to stay beside the binary or the factory modules vanish.

  VST2  This release does not install or update VST2. Projects do not
        convert to VST3 automatically. Keep the old plug-in's full folder
        and scan path. Do not uninstall the old version first.

  MSVC runtime      MSVCP140.dll, VCRUNTIME140.dll and VCRUNTIME140_1.dll sit
                    beside each binary - all installed formats carry their own.

What the four pages are
-----------------------
  FX        the effect chain - the same ten effects as the synth's FX page, in
            a chain whose order you set: compressor, filter, distortion, phaser,
            chorus, flanger, delay, reverb, EQ and frequency shifter. Each one
            has its own on/off switch.
  MODULES   six factory effects including Tidefold and Tide Teeth, plus
            your own WASM effects. User modules and their panels take
            priority over factory modules with the same name.
  MATRIX    the modulation sources and how they are routed to effect
            parameters - this is what turns a static effect into a moving one.
  PRESETS   the preset browser. The Sessions pack ships with the synth only.
            FX shares the synth's content library. The default preset
            folder is Documents\ErraSynth\Presets\.

It has no TRANSCRIBE page (that analyses audio into notes - a sound-source
feature), so this install carries no ONNX runtime and no model file. That is
also why it is the smaller download.

Your own files
--------------
Nothing of yours is in the install folders, and this folder only holds the
program. First launch creates your content folder:

  %APPDATA%\ErraSynth\      machine state: settings, logs. Nothing worth
                            keeping if you move to another machine.

  Documents\ErraSynth\      your content - shared with the synth if you have it.
                            Presets\, Wavetables\, Modules\, Mascots\, Skins\,
                            Agent\skills\, Generated\.

Deleting or reinstalling this product never touches either of those.

Updating
--------
Run a newer installer over the old one and let it replace the files. Do not
remove the old version first - there is no uninstall-then-install step. Close
your DAW before running it, or Windows will not let go of a plug-in that is
currently loaded. Then rescan in the host.

Uninstalling
------------
Use Windows Settings > Apps and select the current version of ErraSynth FX.
Do not run old unins*.exe files left in the installation root. Their logs may
include the current standalone app, VST3 and legacy VST2. Keep the entire VST2
folder and host scan path. If the entry is missing or duplicated, check the
product, version and installation scope before proceeding.

"Uninstall ErraSynth FX" removes the program and the plug-ins it installed. It
does not touch Documents\ErraSynth or %APPDATA%\ErraSynth, and it does not touch
the synth.

Licensing
---------
ErraSynth FX is free software under the GNU GPL version 3. It embeds JUCE 8
(AGPLv3) and is built on a fork of vital (GPLv3), plus the fonts and libraries
listed in licences\. See:
  licences\GPLv3.txt      ErraSynth itself
  licences\NOTICE.md      everything else, component by component
  SOURCE.md               where the source for this exact build comes from
Distributing this folder means distributing those licences with it - leave the
licences\ folder where it is.

Select a theme from SKIN. If Mist, Porcelain or Graphite is missing, copy the missing themes from the installation Skins folder to your ErraSynth skins folder.
