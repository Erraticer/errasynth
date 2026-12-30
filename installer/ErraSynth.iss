; ErraSynth installer script (Inno Setup 6)
;
; Build it with:   bash pack-installer.sh          (repo root, not scripts/)
; Or by hand:      ISCC.exe /DReleaseDir=<packed release> /DAppVersion=<ver> installer\ErraSynth.iss
;
; The decisions baked in here are load-bearing, not style:
;
; 1. Default install is for all users, so a double-click puts the plug-ins where
;    a DAW actually scans and nothing has to be configured by hand afterwards.
;    The price is one UAC prompt, which is the normal price of an installer.
;    The mode page still offers "install for me only" for anyone who cannot
;    elevate. Every destination below is derived from the chosen mode rather than
;    hardcoded, so both work.
;
;    This reverses the earlier "per-user by default" choice, and the reason is
;    measurable rather than stylistic: a per-user install writes VST3 to
;    %LOCALAPPDATA%\Programs\Common\VST3, which appears in no DAW's plug-in
;    search list on the machine this was checked against (see DefaultVst2Dir in
;    [Code] for the registry key involved). The install looked like it had
;    succeeded and was invisible to the host - the worst kind of failure to hand
;    to a tester, because there is nothing on screen to report.
;
; 2. VST3 goes in as a bundle, never as a bare .vst3 file. The plugin finds its
;    factory Modules/ by asking the OS which file it was loaded from, so a bare
;    file dropped in Common Files\VST3 would put Modules\ in a folder shared
;    with every other vendor on the machine. Inside the bundle the same lookup
;    lands in Contents\x86_64-win\Modules\ and stays ours.
;
; 3. VST2 lands in an ErraSynth\ subfolder of whatever folder you pick. VST2
;    has no standard location, and the plugin again needs Modules\ beside the
;    binary, so giving it a folder of its own keeps a host's plug-in directory
;    clean. The page explains this to whoever is installing.
;
; 4. Uninstall deliberately does not touch Documents\ErraSynth (presets,
;    wavetables, modules, AI skills) or %APPDATA%\ErraSynth (settings, logs).
;    There is no [UninstallDelete] section: the uninstaller removes only what
;    it copied. Those two folders are the user's, and losing a preset library
;    to an uninstall is not a thing this installer is allowed to do.
;
; 5. The wizard shows a short LICENCE-NOTICE.txt, not the 35 KB GPLv3 text, and
;    has no Information page. Both of those were compliance artifacts being
;    used as UI: the licence page made a tester scroll a wall of legal text, and
;    the info page displayed SOURCE.md, whose "how to get it" paragraph reads as
;    an accusation aimed at whoever handed them the installer. The requirements
;    themselves are unchanged - GPLv3 section 6 is satisfied by SOURCE.md and
;    licences\ being *installed* into {app}, which they still are (see [Files]).
;    The wizard only has to say which licences apply and where they are.
;
; 6. README.txt that lands in the install folder is README-installed.txt, a
;    file written for someone who already ran this installer. The release's own
;    README.txt is a by-hand copying guide for the green package; installing it
;    told the user to copy files that were already in place, to the all-users
;    path even when they had installed per-user.
;
; 7. Re-running a newer installer upgrades the existing install instead of
;    adding a second one. That is what the stable AppId above buys, and it is
;    the whole reason the file has a [Code] section at all: Inno remembers
;    {app}, the task selection and the program group on its own, but it knows
;    nothing about the VST2 folder, which this script asks for in a page of its
;    own. So that one answer is saved and read back by hand (see
;    RegisterPreviousData / InitializeWizard). Without it every upgrade would
;    reset the VST2 page to the built-in default - and since VST2 has no
;    standard location, that default is a guess, so the update would land
;    somewhere the host does not scan and the new build would look like it never
;    arrived.
;
; 8. The default on the VST2 page is taken from the host's own plug-in search
;    list when there is one (FL Studio keeps its list in the registry), then from
;    the common VST2 folders that actually exist, and only then from a fixed
;    guess. VST2 has no standard location, so any fixed guess is wrong on some
;    machines - and a wrong default here means the user clicks through, the
;    install reports success, and the plug-in sits somewhere their DAW never
;    looks. Not the same failure as decision 1: that one was ours to fix, this
;    one is only ours to warn about. See DefaultVst2Dir in [Code].
;
; 9. The wizard speaks the user's language: Chinese as well as English. The
;    pages Inno owns come from a .isl, but everything this script writes itself
;    - the VST2 page, the two message boxes, the task and Run-list entries, and
;    both files that land in {app} - was English string literals, and a
;    translation that leaves the four paragraphs the user must actually read in
;    English is not a translation. So those strings moved into [CustomMessages],
;    and the files whose contents cannot be localised by Inno at all (the
;    licence notice, the installed README) have a Chinese twin selected by
;    ActiveLanguage.
;
;    Two traps live here. The .isl from jrsoftware.org is UTF-8 *without* a BOM
;    while declaring LanguageCodePage=936, so Inno reads it as GBK and every
;    character comes out as mojibake - the BOM is not optional. And
;    [Languages] order is load-bearing: Inno falls back to the first entry, so
;    English has to stay first or an English-only machine gets a Chinese
;    installer.
;
; 10. Setup refuses to start while a plug-in file is held open by a running
;    program, and names the file rather than the process. Three files are probed,
;    one per format - the standalone exe, the VST3 binary, the VST2 dll in the
;    folder the user picked - because a host with the plug-in in a project holds
;    exactly that format's binary, and the DLLs beside it are freed by the same
;    action.
;
;    Why a probe when CloseApplications=yes is already here: Inno's Restart
;    Manager pass offers to close the blocking programs itself, and the program
;    in this case is usually a DAW with an unsaved project in it. Closing it for
;    the user is the one outcome worse than a failed update. So the probe runs
;    first - PrepareToInstall fires before Restart Manager's pass - stops the
;    install with a sentence that says "save your work", and leaves the wizard
;    open, which makes "click Install again" a retry rather than a restart of
;    Setup. The auto-close offer is left in place for the case the probe cannot
;    predict; it just never gets reached in the case that matters.
;
;    Measured, not assumed: with a process holding the file the probe reports
;    held and Setup exits with code 7 before writing anything; with the file
;    free, missing, or read-only it reports not-held. That last case is why the
;    probe asks for read access with no sharing instead of read/write - asking
;    for write made a read-only file look like one in use, which would refuse a
;    perfectly good install.
;
; 11. PluginWizard.iss shows format paths before and after installation.

#ifndef NoVst2
  #error Use ERRA_PACK_VST2=0. Legacy distribution is disabled.
#endif
#ifdef SessionsDir
  #ifndef SessionsCount
    #error Missing SessionsCount
  #endif
  #ifndef SessionsHelper
    #error Missing SessionsHelper
  #endif
#else
  #ifndef LiteInstrument
    #error Full installer requires SessionsDir and SessionsHelper
  #endif
  #ifdef SessionsHelper
    #error Missing SessionsDir
  #endif
#endif
#ifndef ReleaseDir
  #error ReleaseDir is not defined - pass /DReleaseDir=<path to a packed release folder>
#endif
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef AppHash
  #define AppHash "unknown"
#endif
#ifndef AppFooter
  #define AppFooter ""
#endif

#define AppName "ErraSynth"
#define AppPublisher "ErraSynth"
#define AppExeName "ErraSynth.exe"

#define HasBridge
#define Vst2Key "Vst2Dir"

[Setup]
#ifdef NoVst2
; Keep the legacy unins*.dat outside the new log chain.
UninstallFilesDir={app}\Uninstall-Standalone-VST3
UninstallLogMode=append
#endif
; Stable AppId: the same GUID across versions is what lets a newer installer
; replace an older install instead of sitting beside it in Add/Remove Programs.
AppId={{8E3A2C41-5B7D-4F2A-9C63-1D4E7B20A5F8}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
VersionInfoVersion={#AppVersion}.0
VersionInfoCompany={#AppPublisher}
VersionInfoDescription={#AppName} setup
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#AppVersion}
DefaultDirName={code:ProgramsBase}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
; Default all users (decision 1). "commandline" alongside "dialog" so the mode
; can also be forced for an unattended run: /ALLUSERS or /CURRENTUSER.
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
; Inno's default here is "yes", NOT "auto" - it really does ask which language
; to use every time there is more than one [Languages] entry, even on a machine
; whose language it has already identified. So a Chinese user got a language
; dialog whose only choice was the one already preselected, then a Chinese
; wizard: one click for nothing.
; "auto" shows the same dialog only when no entry matches the machine, so the
; dialog still appears exactly where it earns its keep - on a machine that is
; neither Chinese nor English, where guessing would be wrong.
ShowLanguageDialog=auto
Compression=lzma2/max
SolidCompression=yes
OutputDir=..\releases
OutputBaseFilename={#AppName}_Setup_v{#AppVersion}
UninstallDisplayName={#AppName} {#AppVersion}
UninstallDisplayIcon={uninstallexe}

; Closing a host that has the plug-in loaded (decision 10).
;
; Inno's default list of files to check is "*.exe,*.dll,*.chm". That covers the
; standalone app and the VST2 build (ErraSynth.dll) - and misses the VST3 build
; entirely, because its binary is Contents\x86_64-win\ErraSynth.vst3 and ".vst3"
; is not on the list. So a user updating with their DAW open would get the VST2
; copy replaced and the VST3 copy fail. That asymmetry is worse than failing on
; both: the install reports success and only the older formats actually moved.
;
; Fixed by adding the extension rather than by detecting hosts by name. The
; Restart Manager asks the OS which process holds the file, so it needs no list
; of DAW executables, keeps working for a host nobody thought of, and this
; script never has to guess where a given DAW keeps its binaries.
CloseApplications=yes
CloseApplicationsFilter=*.exe,*.dll,*.chm,*.vst3
; Deliberately not "yes". A host holds unsaved work, and an installer that
; silently relaunches it is making a decision that belongs to the user. Inno
; names the processes and waits; reopening them is the user's call. With
; RestartApplications=no the install still proceeds once the files are free.
RestartApplications=no
;
; CloseApplications stays "yes" even though its dialog offers to close the
; blocking programs itself, which is the one outcome worth avoiding here: a DAW
; shot down with an unsaved project costs the user more than a failed update.
; The guard against that is PrepareToInstall in [Code], which runs *before*
; Restart Manager and refuses to start while a plug-in file is held - so the
; offer to auto-close is never reached in the case that matters. What remains
; for Restart Manager is the file nobody predicted (a mascot png open in an
; image viewer), and for that its default behaviour is the right one.

; The same mark the binaries are built with, so the wizard, the desktop shortcut,
; the taskbar and Add/Remove all show the product instead of Inno's default box.
; Inno wants a real .ico containing 16/32/48/256; the generator emits 16..256 as
; uncompressed DIB entries, which open everywhere (see _ws/_make_icon.py for why
; the PNG-encoded variant Pillow produces by default is not good enough here).
; Note this is the .ico, while CMakeLists.txt points ICON_BIG at the .png: JUCE
; cannot read .ico and Inno will not take a .png.
SetupIconFile=..\resources\branding\ErraSynth.ico
; No LicenseFile here. The wizard is bilingual, the notice has to be as well,
; and [Setup] holds one value while [Languages] holds one per language - so the
; file is chosen there (decision 9). Compliance is unchanged: whatever is shown
; on the page, the full texts still install into {app}\licences.
; No InfoBeforeFile. It used to show SOURCE.md, which is a compliance record
; written for whoever redistributes the build, not for whoever installs it.

[Languages]
; English is listed first: Inno selects whichever entry matches the machine's
; language and falls back to the first one when nothing matches. Order is not
; cosmetic - putting Chinese first would hand an English-only machine a Chinese
; wizard with no way out but the language dialog.
Name: "english"; MessagesFile: "compiler:Default.isl"; \
    LicenseFile: "LICENCE-NOTICE.txt"
Name: "chinesesimplified"; MessagesFile: "ChineseSimplified.isl"; \
    LicenseFile: "LICENCE-NOTICE.zh-CN.txt"

; Everything the user reads and that Inno cannot translate for us lives here,
; once per language. The wizard's own pages (welcome, folder, ready, progress)
; come from the .isl files and need nothing.
;
; Keys prefixed with a language name apply to that language only; an unqualified
; key would apply to all of them. Both languages are spelled out rather than
; leaving English as the fallback, so a missing translation is a visible blank
; instead of a silently English string in a Chinese wizard.
[Messages]
; ReadyLabel2a, not WelcomeLabel2. Two separate reasons, both measured:
;
;  * Inno's DisableWelcomePage defaults to yes, so there is no welcome page and
;    WelcomeLabel2 is a message no user ever sees. The built wizard's first page
;    is the licence.
;  * The key is spelled ReadyLabel2a / ReadyLabel2b in Inno 6.7 - plain
;    ReadyLabel2 gets "Message name not recognized" as a compile warning and is
;    silently dropped. a is the variant with a Back button, b the one without;
;    both carry the warning so neither path loses it.
;
; The last page before the Install button cannot be skipped, which is what makes
; it the right place for this: the user still has one click in which to go back.
english.ReadyLabel2a=Click Install to continue with the installation, or click Back if you want to review or change any settings.%n%nIf a DAW or host has ErraSynth loaded in a project, save that project and close the host first. Setup stops rather than replace a file a running program is holding, and it will name the file when it does.
chinesesimplified.ReadyLabel2a=点击「安装」继续此安装程序。如果您想重新查看或修改任何设置，点击「上一步」。%n%n如果有宿主（DAW）正在工程里加载着 ErraSynth，请先保存那个工程并关闭宿主。Setup 不会强行替换被程序占着的文件 —— 遇到这种情况会停下来，并告诉你是哪一个。
english.ReadyLabel2b=Click Install to continue with the installation.%n%nIf a DAW or host has ErraSynth loaded in a project, save that project and close the host first. Setup stops rather than replace a file a running program is holding, and it will name the file when it does.
chinesesimplified.ReadyLabel2b=点击「安装」继续此安装程序。%n%n如果有宿主（DAW）正在工程里加载着 ErraSynth，请先保存那个工程并关闭宿主。Setup 不会强行替换被程序占着的文件 —— 遇到这种情况会停下来，并告诉你是哪一个。

[CustomMessages]
#ifdef SessionsDir
#if Int(SessionsCount) > 420
english.SessionsTask=Add all {#SessionsCount} MIDI presets, including new previews (optional, keep existing files)
chinesesimplified.SessionsTask=添加全部 {#SessionsCount} 份含 MIDI 的预设（含新增预览音色，可取消，保留同名文件）
#else
english.SessionsTask=Add {#SessionsCount} Sessions presets with MIDI to my library (keep existing files)
chinesesimplified.SessionsTask=添加 {#SessionsCount} 份含 MIDI 的 Sessions 预设到我的内容库，保留同名文件
#endif
english.SessionsFailed=Sessions import incomplete. Run Sessions\AddSessions.exe in the installation folder as the intended user without elevation.
chinesesimplified.SessionsFailed=预设导入未完成。请用目标账户普通权限运行安装目录内的 Sessions\AddSessions.exe。
#endif
english.AgentGroup=External agents
chinesesimplified.AgentGroup=外部助手
english.RequiredBridge=Agent Bridge (required)
chinesesimplified.RequiredBridge=Agent Bridge（必装）
english.BridgeIncomplete=Agent Bridge update incomplete
chinesesimplified.BridgeIncomplete=Agent Bridge 更新未完成
english.BridgeProblem=Cannot update or verify Agent Bridge. Close Bridge and Draft, check folder permissions and retry.%n%1
chinesesimplified.BridgeProblem=无法更新或核验 Agent Bridge。请关闭 Bridge 和 Draft，检查目录权限后重试。%n%1
english.AgentSkillTask=Register ErraSynth Skill for this user in Codex and compatible agents (.agents)
chinesesimplified.AgentSkillTask=为当前用户注册 ErraSynth 技能，供 Codex 和兼容助手使用（.agents）
english.AgentSkillFailed=ErraSynth installed. Skill registration was skipped or failed. Check for an existing or modified skill. See README.txt for manual registration.
chinesesimplified.AgentSkillFailed=ErraSynth 已安装。技能注册已跳过或未成功，请检查是否有同名或已修改的技能。手动注册方法见 README.txt。
english.DesktopIconTask=Create a desktop shortcut for the standalone app
chinesesimplified.DesktopIconTask=为独立版程序创建桌面快捷方式

english.ShortcutsGroup=Shortcuts:
chinesesimplified.ShortcutsGroup=快捷方式：

english.LaunchApp=Launch ErraSynth
chinesesimplified.LaunchApp=运行 ErraSynth

english.InUseBody=Setup cannot replace ErraSynth's files because a program has this one open:%n%n%1%n%nClose that program and click Install again. If it is the ErraSynth app itself, closing its window is enough.%n%nSetup will not close it for you: if it is a host with a project open, whatever is unsaved in that project is worth more than this update finishing by itself.
chinesesimplified.InUseBody=Setup 无法替换 ErraSynth 的文件，因为有个程序正打开着这个文件：%n%n%1%n%n请关掉那个程序，再点一次「安装」。如果那就是 ErraSynth 本身，关掉它的窗口就够了。%n%nSetup 不会替你关掉它：如果那是一个开着工程的宿主，工程里没保存的东西比这次更新跑完更重要。

; Named on its own line so an unnamed holder leaves no empty colon behind: the
; code only appends this sentence when tasklist actually answered.
english.InUseWho=The program holding it: %1 - save your work there first.
chinesesimplified.InUseWho=占用它的程序：%1 —— 请先在那里保存你的工作。

; Not a refusal. A mapped plug-in does not stop Setup from replacing its file,
; so this is the one case where continuing is safe and still worth a question:
; the host keeps running the code it loaded at startup, so it will not say 0.4.1
; until it restarts - and "the update did nothing" is the report that follows
; from not saying so. Asked once, at the last moment before writing.
english.HostLoaded=These programs have ErraSynth loaded right now:%n%n%1%n%nSetup can replace the files while they run, so nothing you have open is lost. What they will not do is pick up the new version until each one restarts - until then they keep using the copy they loaded when they started.%n%nYes installs now, and the update takes effect the next time each of them starts. No stops here so you can save and close them first.
chinesesimplified.HostLoaded=这些程序此刻正加载着 ErraSynth：%n%n%1%n%nSetup 可以在它们运行着的时候替换文件，你打开着的东西不会丢。但它们要到各自重启之后才会用上新版本 —— 在那之前，它们用的还是自己启动时加载的那一份。%n%n点「是」现在就装，新版本在它们下次启动时生效。点「否」先停在这里，让你去保存并关掉它们。

; Shown by PrepareToInstall's return value, so the wizard stays open behind it.
; Says what did not happen first: someone who just chose to stop wants to know
; that nothing has been half-written.
english.HostLoadedStop=Stopped at your request - nothing has been changed.%n%nSave your work in those programs and close them, then click Install again. The wizard stays open, so nothing you already answered has to be entered twice.
chinesesimplified.HostLoadedStop=按你的选择停下了，硬盘上还没有任何改动。%n%n在那几个程序里保存好你的工作、关掉它们，再点一次「安装」。向导不会关，已经填过的东西不用重填。

english.RemovedMsg=ErraSynth has been removed.%n%nYour own material was left where it was, on purpose:%n   Documents\ErraSynth     presets, wavetables, modules, AI skills%n   %%APPDATA%%\ErraSynth     settings and logs%n%nDelete those two folders yourself if you really want them gone.
chinesesimplified.RemovedMsg=ErraSynth 已卸载。%n%n你自己的文件被有意保留在原处：%n   Documents\ErraSynth     预设、波表、模块、AI 技能%n   %%APPDATA%%\ErraSynth     设置与日志%n%n如果你确实想清掉，请自行删除这两个目录。

#include "PluginOptions.iss"

[Tasks]
#ifdef SessionsDir
Name: "sessions"; Description: "{cm:SessionsTask}"
#endif
Name: "agentskill"; Description: "{cm:AgentSkillTask}"; GroupDescription: "{cm:AgentGroup}"
Name: "desktopicon"; Description: "{cm:DesktopIconTask}"; GroupDescription: "{cm:ShortcutsGroup}"; Components: standalone

[Registry]
; VST2/VST3 can live on a different drive from the application.
Root: HKA; Subkey: "Software\ErraSynth"; ValueType: string; ValueName: "AgentBridge"; ValueData: "{app}\AgentBridge"; Flags: uninsdeletevalue uninsdeletekeyifempty

[Files]
#ifdef SessionsDir
Source: "{#SessionsDir}\*.errasynth"; DestDir: "{app}\Sessions\Presets\ErraSynth Sessions"; Tasks: sessions; Flags: recursesubdirs ignoreversion
Source: "{#SessionsHelper}"; DestDir: "{app}\Sessions"; DestName: "AddSessions.exe"; Tasks: sessions; Flags: ignoreversion
#endif
Source: "Skins\*.erratheme"; DestDir: "{app}\Skins"; Flags: ignoreversion
Source: "Skins\*.erratheme"; DestDir: "{userdocs}\ErraSynth\Skins"; Flags: onlyifdoesntexist uninsneveruninstall
Source: "{#ReleaseDir}\AgentBridge\*"; DestDir: "{app}\AgentBridge"; Flags: ignoreversion recursesubdirs createallsubdirs

; The standalone app, with its factory modules in the Modules\ folder it looks
; for beside itself. The MSVC runtime DLLs come along unasked: this entry
; recurses into the release's Standalone\ folder, where they sit next to the exe.
;
; ErraSynth FX.exe is excluded. Since 2026-11-22 the shared payload carries both
; products, so a bare Standalone\* would install the FX standalone app inside the
; synth's {app} - an exe the user did not ask for, with no FX plug-ins beside it,
; removed again when they uninstall the synth. The FX has its own wizard.
Source: "{#ReleaseDir}\Standalone\*"; DestDir: "{app}"; \
    Excludes: "ErraSynth FX.exe"; \
    Flags: ignoreversion recursesubdirs createallsubdirs; Components: standalone

; The VST3 bundle. DestDir names the bundle folder itself, so Contents\ and
; everything under it arrives intact - the MSVC runtime included, since the
; release puts it in Contents\x86_64-win\ beside the .vst3 binary.
Source: "{#ReleaseDir}\VST3\ErraSynth.vst3\*"; DestDir: "{code:Vst3Dir}\ErraSynth.vst3"; \
    Flags: ignoreversion recursesubdirs createallsubdirs; Components: vst3

; The VST2 build, into its own subfolder so the modules stay with it.
#ifndef NoVst2
Source: "{#ReleaseDir}\VST\ErraPresetIndex.exe"; DestDir: "{code:Vst2BaseDir}\ErraSynth"; Flags: ignoreversion; Components: vst2
Source: "{#ReleaseDir}\VST\ErraSynth.dll"; DestDir: "{code:Vst2BaseDir}\ErraSynth"; \
    Flags: ignoreversion; Components: vst2
Source: "{#ReleaseDir}\VST\Modules\*"; DestDir: "{code:Vst2BaseDir}\ErraSynth\Modules"; \
    Flags: ignoreversion recursesubdirs createallsubdirs; Components: vst2
Source: "{#ReleaseDir}\VST\ModuleKit\*"; DestDir: "{code:Vst2BaseDir}\ErraSynth\ModuleKit"; \
    Flags: ignoreversion recursesubdirs createallsubdirs; Components: vst2

; The factory characters, for the same reason and into the same folder as the
; modules above: the plugin looks beside whichever binary was loaded, so the VST2
; copy needs its own mascots\. The other two formats get theirs for free - their
; entries above recurse into the release folders, where pack-release.sh has
; already put a mascots\ beside each binary.
Source: "{#ReleaseDir}\VST\mascots\*"; DestDir: "{code:Vst2BaseDir}\ErraSynth\mascots"; \
    Flags: ignoreversion recursesubdirs createallsubdirs; Components: vst2

; The MSVC runtime the VST2 build loads. The other two formats get theirs for
; free - their entries above recurse into their folders and pick the DLLs up on
; the way - but the line above names a single file, so this one needs its own.
;
; Windows resolves an import from the directory of the module being loaded
; before it falls back to System32, so a copy here is what lets the plug-in
; load on a machine that has never had a Visual C++ redistributable installed.
;
; Excludes rather than a source line per DLL: the rule is "ship whatever runtime
; sits beside the build", and a hand-written list of three names would quietly
; ship an incomplete set the day a fourth one appears - a break that only shows
; up on a stranger's machine, which is the expensive kind.
;
; ErraSynth FX.dll is excluded too, and for a different reason: it is the other
; product's plug-in, and VST\ now holds both. Copying it here would put an FX
; plug-in inside the synth's VST2 folder, where uninstalling the synth would
; take it away again.
Source: "{#ReleaseDir}\VST\*.dll"; DestDir: "{code:Vst2BaseDir}\ErraSynth"; \
    Excludes: "ErraSynth.dll,ErraSynth FX.dll"; Flags: ignoreversion; Components: vst2

; The transcribe engine's model, for the VST2 build only. Standalone and VST3 get
; theirs from the recursive entries above; this format names its files one by
; one, so models\ has to be named too. Left out, this build alone would report
; "engine unavailable" while the same binary in the other two formats transcribes
; - the kind of difference nobody thinks to check, because it is one installer.
Source: "{#ReleaseDir}\VST\models\*"; DestDir: "{code:Vst2BaseDir}\ErraSynth\models"; \
    Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist; Components: vst2
#endif

; GPLv3 section 6 says the licence and the corresponding-source pointer travel
; with the binary. They are small; they go next to it. Note this is the release's
; SOURCE.md - installed, but deliberately not shown as a wizard page (decision 5).
Source: "{#ReleaseDir}\licences\*"; DestDir: "{app}\licences"; Flags: ignoreversion
Source: "{#ReleaseDir}\SOURCE.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ReleaseDir}\VERSION.txt"; DestDir: "{app}"; Flags: ignoreversion

; The mascot authoring tools: check a character you drew, and preview it moving.
; They sit at the top of {app} rather than inside any format's folder because they
; belong to neither binary - and Documents\ErraSynth\Mascots\README.txt sends the
; author to this exact path, so moving it means editing that text too.
Source: "{#ReleaseDir}\tools\mascot\*"; DestDir: "{app}\tools\mascot"; \
    Flags: ignoreversion

; Not the release's README.txt: that one is the green package's by-hand copying
; guide. This is the counterpart for someone who already ran the installer.
;
; Two source files, one destination. Which one lands depends on the language the
; wizard ran in - same reasoning as the licence page: someone who just clicked
; through a Chinese wizard should not open an English README. Keeping them as
; two files rather than one bilingual file means neither reader wades through
; the other's half.
Source: "README-installed.txt"; DestDir: "{app}"; DestName: "README.txt"; \
    Flags: ignoreversion; Check: WantEnglishReadme
Source: "README-installed.zh-CN.txt"; DestDir: "{app}"; DestName: "README.txt"; \
    Flags: ignoreversion; Check: WantChineseReadme

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Components: standalone
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{code:DesktopBase}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon; Components: standalone

[UninstallRun]
Filename: "{app}\AgentBridge\ErraSynthBridge.exe"; Parameters: "--skill remove"; Tasks: agentskill; Flags: runhidden waituntilterminated skipifdoesntexist; RunOnceId: "ErraSynthSkill"

[Run]
Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchApp}"; \
    Flags: nowait postinstall skipifsilent; Components: standalone; Check: CanLaunch

[Code]
// Constants for the two Win32 calls below. Spelled out rather than imported
// from a header: a script has no headers, and the values are fixed by the API.
const
  ERRA_GENERIC_WRITE = $40000000;
  ERRA_OPEN_EXISTING = 3;
  ERRA_INVALID_HANDLE = -1;
  ERRA_SHARING_VIOLATION = 32;
  ERRA_LOCK_VIOLATION = 33;

function CreateFileW(lpFileName: String; dwDesiredAccess, dwShareMode: DWORD;
  lpSecurityAttributes: Integer; dwCreationDisposition, dwFlagsAndAttributes: DWORD;
  hTemplateFile: Integer): THandle;
  external 'CreateFileW@kernel32.dll stdcall';
function CloseHandle(hObject: THandle): Boolean;
  external 'CloseHandle@kernel32.dll stdcall';
function GetLastError: DWORD;
  external 'GetLastError@kernel32.dll stdcall';

var
  BridgeVerified: Boolean;
  BridgeError: String;

#include "PluginWizard.iss"

// The mandatory payload and its verification must not depend on the saved
// component list. Probe existing files without modifying them. Check every
// installed file against the build input before executing any optional tasks.
function BridgePathOK(const Path, Digest: String; Verify: Boolean): Boolean;
var
  Attr, Err: Integer;
  H: THandle;
begin
  Result := False;
  Attr := TargetAttributes(Path);
  if Attr = -1 then
  begin
    Err := DLLGetLastError;
    Result := not Verify and ((Err = 2) or (Err = 3));
    Exit;
  end;
  if (Attr and $400) <> 0 then Exit; // no redirected Bridge subtrees
  if Digest = '' then
  begin
    Result := (Attr and $10) <> 0;
    Exit;
  end;
  if (Attr and $10) <> 0 then Exit;
  if Verify then
    Result := CompareText(GetSHA256OfFile(Path), Digest) = 0
  else
  begin
    H := CreateFileW(Path, ERRA_GENERIC_WRITE, 0, 0, ERRA_OPEN_EXISTING, 0, 0);
    Result := H <> ERRA_INVALID_HANDLE;
    if Result then CloseHandle(H);
  end;
end;

#define BridgeRoot AddBackslash(ReleaseDir) + "AgentBridge\"
// The reviewed Windows Bridge layout is independent of the incoming stage.
// Update it deliberately when changing Python, PyInstaller or the helper kit.
#define BridgeMissing(str N) (!FileExists(BridgeRoot + N) || FileSize(BridgeRoot + N) <= 0)
#define BridgeSeen 0
#if BridgeMissing("ErraDraft.exe") || \
    BridgeMissing("ErraSynthBridge.exe") || \
    BridgeMissing("monitor_errasynth.ps1") || \
    BridgeMissing("Python-LICENSE.txt")
  #error Incomplete AgentBridge payload (.)
#endif
#if BridgeMissing("_internal\api-ms-win-core-console-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-datetime-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-debug-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-errorhandling-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-fibers-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-fibers-l1-1-1.dll") || \
    BridgeMissing("_internal\api-ms-win-core-file-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-file-l1-2-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-file-l2-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-handle-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-heap-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-interlocked-l1-1-0.dll")
  #error Incomplete AgentBridge payload (_internal)
#endif
#if BridgeMissing("_internal\api-ms-win-core-kernel32-legacy-l1-1-1.dll") || \
    BridgeMissing("_internal\api-ms-win-core-libraryloader-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-localization-l1-2-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-memory-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-namedpipe-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-processenvironment-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-processthreads-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-processthreads-l1-1-1.dll") || \
    BridgeMissing("_internal\api-ms-win-core-profile-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-rtlsupport-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-string-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-synch-l1-1-0.dll")
  #error Incomplete AgentBridge payload (_internal)
#endif
#if BridgeMissing("_internal\api-ms-win-core-synch-l1-2-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-sysinfo-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-sysinfo-l1-2-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-timezone-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-core-util-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-conio-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-convert-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-environment-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-filesystem-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-heap-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-locale-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-math-l1-1-0.dll")
  #error Incomplete AgentBridge payload (_internal)
#endif
#if BridgeMissing("_internal\api-ms-win-crt-process-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-runtime-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-stdio-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-string-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-time-l1-1-0.dll") || \
    BridgeMissing("_internal\api-ms-win-crt-utility-l1-1-0.dll") || \
    BridgeMissing("_internal\base_library.zip") || \
    BridgeMissing("_internal\libcrypto-3.dll") || \
    BridgeMissing("_internal\libffi-8.dll") || \
    BridgeMissing("_internal\libssl-3.dll") || \
    BridgeMissing("_internal\pyexpat.pyd") || \
    BridgeMissing("_internal\python314.dll")
  #error Incomplete AgentBridge payload (_internal)
#endif
#if BridgeMissing("_internal\select.pyd") || \
    BridgeMissing("_internal\ucrtbase.dll") || \
    BridgeMissing("_internal\unicodedata.pyd") || \
    BridgeMissing("_internal\VCRUNTIME140.dll") || \
    BridgeMissing("_internal\VCRUNTIME140_1.dll") || \
    BridgeMissing("_internal\_bz2.pyd") || \
    BridgeMissing("_internal\_ctypes.pyd") || \
    BridgeMissing("_internal\_decimal.pyd") || \
    BridgeMissing("_internal\_hashlib.pyd") || \
    BridgeMissing("_internal\_lzma.pyd") || \
    BridgeMissing("_internal\_multiprocessing.pyd") || \
    BridgeMissing("_internal\_queue.pyd")
  #error Incomplete AgentBridge payload (_internal)
#endif
#if BridgeMissing("_internal\_socket.pyd") || \
    BridgeMissing("_internal\_ssl.pyd") || \
    BridgeMissing("_internal\_uuid.pyd") || \
    BridgeMissing("_internal\_wmi.pyd") || \
    BridgeMissing("_internal\_zstd.pyd")
  #error Incomplete AgentBridge payload (_internal)
#endif
#if BridgeMissing("docs\AGENT_QUICKSTART_ZH.md")
  #error Incomplete AgentBridge payload (docs)
#endif
#if BridgeMissing("errasynth\SKILL.md")
  #error Incomplete AgentBridge payload (errasynth)
#endif
#define BridgeDir
#define BridgeHandle
#define BridgeMore
#sub BridgeEntry
  #define Leaf FindGetFileName(BridgeHandle)
  #define Relative BridgeDir + Leaf
  #if Leaf != "." && Leaf != ".."
    #if DirExists(BridgeRoot + Relative)
      #if Relative != "docs" && Relative != "errasynth" && Relative != "_internal"
        #error Unexpected AgentBridge directory - update verification list
      #endif
    #else
      #expr ++BridgeSeen
    Path := Root + '{#Relative}';
    if not BridgePathOK(Path, '{#GetSHA256OfFile(BridgeRoot + Relative)}', Verify) then Exit;
    #endif
  #endif
#endsub
#sub CheckBridgeFolder
    Path := Root + '{#BridgeDir}';
    if not BridgePathOK(RemoveBackslashUnlessRoot(Path), '', Verify) then Exit;
  #for {BridgeHandle = BridgeMore = FindFirst(BridgeRoot + BridgeDir + "*", faAnyFile); BridgeMore; BridgeMore = FindNext(BridgeHandle)} BridgeEntry
  #if BridgeHandle == 0
    #error Cannot enumerate AgentBridge files
  #endif
  #expr FindClose(BridgeHandle)
#endsub

function CheckBridge(Verify: Boolean): String;
var
  Root, Path, Registered: String;
begin
  Root := ExpandConstant('{app}\AgentBridge\');
  Path := Root;
  try
    try
      #expr BridgeDir = ""
      #expr CheckBridgeFolder
      #expr BridgeDir = "_internal\"
      #expr CheckBridgeFolder
      #expr BridgeDir = "docs\"
      #expr CheckBridgeFolder
      #expr BridgeDir = "errasynth\"
      #expr CheckBridgeFolder
      #if BridgeSeen != 71
        #error Unexpected AgentBridge file count
      #endif
      Path := Root;
      if Verify then
      begin
        if not RegQueryStringValue(HKA, 'Software\ErraSynth', 'AgentBridge', Registered) then Exit;
        if CompareText(Registered, RemoveBackslashUnlessRoot(Root)) <> 0 then Exit;
      end;
      Path := '';
    except
      Log(GetExceptionMessage);
    end;
  finally
    if Path <> '' then Result := FmtMessage(CustomMessage('BridgeProblem'), [Path])
    else Result := '';
  end;
end;

function CanLaunch: Boolean;
begin
  Result := BridgeVerified;
end;

function GetCustomSetupExitCode: Integer;
begin
  if BridgeVerified then Result := 0 else Result := 25;
end;



function FileIsHeld(const Path: String): Boolean;
var
  H: THandle;
  Err: DWORD;
begin
  Result := False;
  // No file there yet means nothing can be holding it. A first install must
  // not be blocked by the check that exists for the second one.
  if not FileExists(Path) then
    Exit;
  H := CreateFileW(Path, ERRA_GENERIC_WRITE, 0, 0, ERRA_OPEN_EXISTING, 0, 0);
  if H <> ERRA_INVALID_HANDLE then
  begin
    CloseHandle(H);
    Exit;
  end;
  Err := GetLastError;
  Result := (Err = ERRA_SHARING_VIOLATION) or (Err = ERRA_LOCK_VIOLATION);
  // One line, kept in the log on purpose: when a user reports "it says a
  // program is using a file and nothing is open", this is the number that
  // decides whether the check was wrong or something really does hold it.
  Log('FileIsHeld ' + Path + ' -> error ' + IntToStr(Err));
end;

// ---------------------------------------------------------------------------
//  Which program holds it.
//
//  Restart Manager is the API for this, and it cannot be called from here: it
//  wants a caller-allocated session key buffer and an array of path pointers,
//  and this script language has neither output buffers nor pointer arithmetic.
//  So the question is put to tasklist, which answers the same thing by reading
//  the same information.
//
//  Two forms, because the two products are loaded differently. A plug-in is a
//  module of its host, so /m names the host. The standalone is nobody's module
//  but its own, and /m does not list a process's own image - measured, it
//  returned nothing for a running copy of itself - so that case is asked for by
//  image name.
//
//  Best effort by design: a file can be held by a plain handle, which belongs
//  to no module and shows up in neither query. Empty means "could not name it",
//  and the message then says a program without saying which.
// ---------------------------------------------------------------------------
function CsvField(const Line: String; Index: Integer): String;
var
  I, Field, StartPos: Integer;
  InQ: Boolean;
begin
  Result := '';
  Field := 0;
  StartPos := 0;
  InQ := False;
  for I := 1 to Length(Line) do
  begin
    if Line[I] = '"' then
    begin
      InQ := not InQ;
      if InQ then
        StartPos := I + 1
      else
      begin
        if Field = Index then
        begin
          Result := Copy(Line, StartPos, I - StartPos);
          Exit;
        end;
        Inc(Field);
      end;
    end;
  end;
end;

// Runs one tasklist query and formats up to three "name (PID n)" results. The
// output goes through a file because Exec cannot capture stdout. Lines that are
// not CSV - tasklist's "no tasks match" notice is prose - simply yield no name.
function ScanTasklist(const TasklistArgs, OutFile: String): String;
var
  Code: Integer;
  RawA: AnsiString;
  Raw, Line, Acc, Name, Pid: String;
  P, Count: Integer;
begin
  Result := '';
  DeleteFile(OutFile);
  if not Exec(ExpandConstant('{cmd}'),
       '/c tasklist ' + TasklistArgs + ' /fo csv /nh > "' + OutFile + '"',
       GetTempDir, SW_HIDE, ewWaitUntilTerminated, Code) then
  begin
    Log('ScanTasklist: Exec returned false');
    Exit;
  end;
  RawA := '';
  if not LoadStringFromFile(OutFile, RawA) then
  begin
    Log('ScanTasklist ' + TasklistArgs + ' -> no output file, exit=' + IntToStr(Code));
    Exit;
  end;
  Log('ScanTasklist ' + TasklistArgs + ' -> ' + IntToStr(Length(RawA)) + ' bytes, exit=' + IntToStr(Code));
  Raw := RawA;
  Acc := '';
  Count := 0;
  P := Pos(#10, Raw);
  while (P > 0) and (Count < 3) do
  begin
    Line := Trim(Copy(Raw, 1, P - 1));
    Raw := Copy(Raw, P + 1, Length(Raw));
    Name := CsvField(Line, 0);
    Pid := CsvField(Line, 1);
    if (Name <> '') and (Pid <> '') then
    begin
      if Acc <> '' then
        Acc := Acc + ', ';
      Acc := Acc + Name + ' (PID ' + Pid + ')';
      Inc(Count);
    end;
    P := Pos(#10, Raw);
  end;
  Result := Acc;
end;

function WhoHolds(const Path: String): String;
var
  Base, OutFile: String;
begin
  Result := '';
  Base := ExtractFileName(Path);
  if Base = '' then
    Exit;
  OutFile := ExpandConstant('{tmp}\errasynth-inuse.csv');
  Result := ScanTasklist('/m "' + Base + '"', OutFile);
  if (Result = '') and (LowerCase(ExtractFileExt(Base)) = '.exe') then
    Result := ScanTasklist('/fi "imagename eq ' + Base + '"', OutFile);
  Log('WhoHolds ' + Base + ' -> [' + Result + ']');
end;

// One file per format is enough to answer "does a host have this loaded": the
// file a host maps is that format's binary, and the DLLs beside it are held for
// the same reason and freed by the same action. The names are the payload's,
// not guesses - Standalone\ErraSynth.exe, Contents\x86_64-win\ErraSynth.vst3,
// and ErraSynth.dll in the folder the VST2 page chose.
function HeldPluginFile: String;
var
  Candidates: array of String;
  I: Integer;
begin
  Result := '';
  SetArrayLength(Candidates, 3);
  if WizardIsComponentSelected('standalone') then
    Candidates[0] := ExpandConstant('{app}\ErraSynth.exe');
  if WizardIsComponentSelected('vst3') then
    Candidates[1] := Vst3Binary(Vst3Dir(''));
#ifndef NoVst2
  if WantVst2 then
    Candidates[2] := Vst2BaseDir('') + '\ErraSynth\ErraSynth.dll';
#endif

  for I := 0 to GetArrayLength(Candidates) - 1 do
    if (Candidates[I] <> '') and FileIsHeld(Candidates[I]) then
    begin
      Result := Candidates[I];
      Exit;
    end;
end;

// ---------------------------------------------------------------------------
//  Which running programs have the plug-in loaded.
//
//  This is the case FileIsHeld cannot see, and the reason it exists. Measured:
//  a mapped image can be replaced - Windows lets Setup overwrite a plug-in a
//  host is running, and that host goes on executing the old bytes until it
//  restarts. Nothing fails and nothing is lost; the update is simply not in
//  effect there yet, and "I installed it and the plug-in still says 0.4.0" is
//  the report that follows from not saying so.
//
//  /m by module name, because the module is how the host holds it - there is no
//  file to ask about, and no handle to fail on. VST3 first: that is the format
//  most hosts run. The DLL is the fallback rather than a second question,
//  because the sentence is "restart these", not an inventory.
// ---------------------------------------------------------------------------
function LoadedByHost: String;
var
  OutFile: String;
begin
  // GetTempDir, not {tmp}: measured, cmd.exe started from here cannot create a
  // file inside Inno's private is-XXXX.tmp folder (CreateFile fails with access
  // denied, exec exit 5) even though the installer itself writes there fine.
  // The plain %TEMP% root has no such trouble.
  OutFile := GetTempDir + 'errasynth-loaded.csv';
  Result := ScanTasklist('/m "ErraSynth.vst3"', OutFile);
#ifndef NoVst2
  if Result = '' then
    Result := ScanTasklist('/m "ErraSynth.dll"', OutFile);
#endif

  Log('LoadedByHost -> [' + Result + ']');
end;

// ---------------------------------------------------------------------------
//  Ask that question at startup, and only there.
//
//  Measured, and the measurement is why this is not somewhere nicer: from
//  InitializeSetup a child process starts fine (cmd /c exit 7 answers 7), from
//  CurPageChanged on the Ready page it does not, and from PrepareToInstall it
//  does not either - the same command answers 5, access denied, and no output
//  file is ever created. Something between the first callback and the wizard's
//  first page leaves this process unable to spawn anything, so every tasklist
//  query after that point fails silently and reports "nobody has it open"
//  while a host is running. This is the only place the question can be asked.
//
//  Cost of asking so early: the answer describes the machine as it was when the
//  user double-clicked Setup. A host opened during the wizard is missed, and a
//  host closed during it is still named - both are the tolerable direction. The
//  case this exists for is the common one: a DAW already open when the update
//  is downloaded, and the plug-in quietly staying on the old build afterwards.
// ---------------------------------------------------------------------------
function InitializeSetup: Boolean;
begin
  Result := True;
  HostLoaded := LoadedByHost();
end;

// Called after the Ready page and before the first byte is written - and before
// Restart Manager's own pass, which is the point. Its dialog offers to close the
// blocking program itself; here that program may be holding an unsaved project,
// so the offer must never be reached. Returning a string stops the install and
// leaves the wizard open, which makes "close it and click Install again" a
// retry rather than a restart of Setup.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Held, Who, Loaded: String;
begin
  NeedsRestart := False;
  Result := '';
#ifdef NoVst2
  // Recheck after confirmation in case a target changed.
  Result := DestinationConflict(ExpandConstant('{app}'));
  if Result <> '' then Exit;
#endif
  if not HasFormat then
  begin
    Result := CustomMessage('NeedFormat');
    Exit;
  end;
  Result := CheckBridge(False);
  if Result <> '' then Exit;
  Log('Installation paths: ' + Locations() + Vst3Advice());
  Held := HeldPluginFile();
  Log('PrepareToInstall: held=[' + Held + ']');
  if Held <> '' then
  begin
    Result := FmtMessage(CustomMessage('InUseBody'), [Held]);
    // Naming the program is a separate sentence, and a sentence that is absent
    // when the name is unknown - appending an empty one would print a colon and
    // nothing after it.
    Who := WhoHolds(Held);
    if Who <> '' then
      Result := Result + #13#10#13#10 + FmtMessage(CustomMessage('InUseWho'), [Who]);
    Exit;
  end;
  // Nothing holds a file, but a host may still be running the copy it mapped.
  // That is not grounds for refusing - it is grounds for one question. Default
  // is Yes, which is what SuppressibleMsgBox returns in silent mode: an
  // unattended install keeps the behaviour it had before this dialog existed.
  //
  // The list was collected on the Ready page; it cannot be collected here.
  Loaded := HostLoaded;
  if Loaded = '' then
    Exit;
  if SuppressibleMsgBox(FmtMessage(CustomMessage('HostLoaded'), [Loaded]),
                        mbConfirmation, MB_YESNO, IDYES) <> IDYES then
    Result := CustomMessage('HostLoadedStop');
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  SkillExit: Integer;
begin
  if CurStep = ssPostInstall then
  begin
    BridgeError := CheckBridge(True);
    BridgeVerified := BridgeError = '';
    if not BridgeVerified then Log(BridgeError);
  end;
  if not BridgeVerified then Exit;
#ifdef SessionsDir
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('sessions') then
  begin
    SkillExit := -1;
    if not ExecAsOriginalUser(ExpandConstant('{app}\Sessions\AddSessions.exe'),
         '--quiet', '', SW_HIDE, ewWaitUntilTerminated, SkillExit) or (SkillExit <> 0) then
    begin
      Log('Sessions import incomplete ' + IntToStr(SkillExit));
      if not WizardSilent then
        MsgBox(CustomMessage('SessionsFailed'), mbInformation, MB_OK);
    end
    else
      Log('Sessions import completed');
  end;
#endif
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('agentskill') then
  begin
    if not ExecAsOriginalUser(ExpandConstant('{app}\AgentBridge\ErraSynthBridge.exe'),
         '--skill install', '', SW_HIDE, ewWaitUntilTerminated, SkillExit) or (SkillExit <> 0) then
    begin
      Log('ErraSynth Skill registration failed or skipped ' + IntToStr(SkillExit));
      if not WizardSilent then
        MsgBox(CustomMessage('AgentSkillFailed'), mbInformation, MB_OK);
    end;
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
    if not UninstallSilent then
      MsgBox(CustomMessage('RemovedMsg'), mbInformation, MB_OK);
end;

// Which of the two README-installed files lands in {app}. ActiveLanguage is the
// name from [Languages]; comparing against the Chinese one and letting
// everything else fall through to English means a language added later gets a
// readable file instead of none.
function WantChineseReadme: Boolean;
begin
  Result := ActiveLanguage = 'chinesesimplified';
end;

function WantEnglishReadme: Boolean;
begin
  Result := not WantChineseReadme;
end;
