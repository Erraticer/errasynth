[Messages]
english.PrivilegesRequiredOverrideText1=Install %1 for all users to use the system VST3 folder (administrator rights required). Some hosts, including FL Studio, may miss current-user plug-ins.
chinesesimplified.PrivilegesRequiredOverrideText1=建议为所有用户安装 %1，需要管理员权限。仅为我安装时，FL Studio 等宿主可能找不到 VST3。
english.FinishedLabel=Setup has finished installing [name].
chinesesimplified.FinishedLabel=[name] 已安装完成。

[CustomMessages]
english.AllFormats=Full installation
chinesesimplified.AllFormats=完整安装
english.CustomFormats=Custom installation
chinesesimplified.CustomFormats=自定义安装
english.Standalone=Standalone app
chinesesimplified.Standalone=独立版
english.ModernPlugin=VST3 plug-in
chinesesimplified.ModernPlugin=VST3 插件
english.BrowseProduct=Select the existing {#AppName} folder or a parent folder. Setup adds the {#AppName} subfolder only to a parent folder.
chinesesimplified.BrowseProduct=请选择现有的 {#AppName} 安装目录，或选择上级目录以自动添加 {#AppName} 子目录。
#ifndef NoVst2
english.LegacyPlugin=VST2 plug-in for older hosts and projects
chinesesimplified.LegacyPlugin=VST2 插件（兼容旧宿主和工程）
english.NeedFormat=Select the standalone app or at least one plug-in format.
chinesesimplified.NeedFormat=请至少选择独立版、VST3 或 VST2 中的一项。
english.Vst2Title=VST2 search folder
chinesesimplified.Vst2Title=VST2 扫描目录
english.Vst2Subtitle=Select the folder your host scans for VST2 plug-ins.
chinesesimplified.Vst2Subtitle=请选择宿主扫描 VST2 插件的目录。
english.Vst2Body=Setup creates a {#AppName} subfolder here. To skip VST2, go back and clear its checkbox.%n%nSuggested folder from %1.
chinesesimplified.Vst2Body=安装程序会在此目录下创建 {#AppName} 子目录。如需跳过 VST2，请返回上一步取消勾选。%n%n当前建议来自%1。
english.Vst2Field=VST2 folder
chinesesimplified.Vst2Field=VST2 目录
english.PriorPath=your previous installation
chinesesimplified.PriorPath=上次安装
english.StandardPath=common installation locations
chinesesimplified.StandardPath=常用安装位置
#endif

#ifdef NoVst2
english.NeedFormat=Select the standalone app or VST3.
chinesesimplified.NeedFormat=请至少选择独立版或 VST3。
english.UpdateInPlace=Setup updates the selected components at the locations below. No manual uninstall is needed.
chinesesimplified.UpdateInPlace=将直接更新下列位置的已选组件，无需手动卸载。
english.SharedRuntime=This component would replace files shared with a VST2 plug-in. Keep the old files. To update another format, select only that format if its location is safe.%n%1
chinesesimplified.SharedRuntime=此组件会改写旧 VST2 插件共用的文件。请保留旧文件。如果另一格式没有冲突，可仅勾选该格式更新。%n%1
english.OtherScope=This folder belongs to an installation for a different user scope. Use the original install scope to update it in place.%n%1
chinesesimplified.OtherScope=此目录已有另一安装范围的版本。请按原来的“所有用户”或“仅当前用户”范围直接更新。%n%1
english.OtherProduct=This folder belongs to the other ErraSynth product. Keep the two products separate.%n%1
chinesesimplified.OtherProduct=此处已有另一款 ErraSynth 产品，请分开存放乐器和效果器。%n%1
english.WrongTarget=Setup cannot use this path without conflicting with another file or folder.%n%1
chinesesimplified.WrongTarget=目标与现有文件、目录或插件包位置冲突，无法写入。%n%1
english.CannotVerify=Setup cannot check this location. Check access and try again.%n%1
chinesesimplified.CannotVerify=无法核实目标位置，请检查访问权限后重试。%n%1
english.LegacyNotice=This installer does not include VST2. Keep the old folder for existing projects. Earlier files may remain after uninstall.%nKeep its scan path. To uninstall, use the current entry in Windows Settings > Apps. Do not run old unins*.exe files in the installation folder. They may remove existing plug-ins.
chinesesimplified.LegacyNotice=本安装包不含 VST2。请为旧工程保留原目录。卸载后旧版文件可能保留。%n请保留宿主扫描路径。卸载请从 Windows 设置中的“应用”选择当前版本。请勿运行安装目录遗留的 unins*.exe，以免误删插件。
#endif
english.Vst3Caution=Some hosts may miss per-user VST3 plug-ins. For FL Studio, use all-users setup (/ALLUSERS).
chinesesimplified.Vst3Caution=部分宿主可能找不到当前用户的 VST3。使用 FL Studio 时建议为所有用户安装（/ALLUSERS）。
english.OtherCopy=Another VST3 copy exists. Your host may load it first. Setup leaves it in place.
chinesesimplified.OtherCopy=另一目录已有同名 VST3，宿主可能优先加载它。本次不会移除该副本。
english.KeepOld=Clearing a component skips its update. Existing copies are kept.
chinesesimplified.KeepOld=取消勾选只会跳过本次更新，已有文件仍保留。
english.Skipped=Skipped
chinesesimplified.Skipped=已跳过
english.OpenVst3=Open VST3 folder
chinesesimplified.OpenVst3=打开 VST3 文件夹
english.OpenFailed=Could not open this folder. Copy its path from the summary.
chinesesimplified.OpenFailed=无法打开文件夹，请从安装摘要复制路径。
english.Rescan=Restart your host and rescan plug-ins.
chinesesimplified.Rescan=请重启宿主并重新扫描插件。

[Types]
Name: "full"; Description: "{cm:AllFormats}"
Name: "custom"; Description: "{cm:CustomFormats}"; Flags: iscustom

[Components]
Name: "standalone"; Description: "{cm:Standalone}"; Types: full
Name: "vst3"; Description: "{cm:ModernPlugin}"; Types: full
#ifndef NoVst2
Name: "vst2"; Description: "{cm:LegacyPlugin}"; Types: full
#endif

#ifdef HasBridge
Name: "bridge"; Description: "{cm:RequiredBridge}"; Types: full custom; Flags: fixed
#endif
