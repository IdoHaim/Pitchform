; Pitchform - Windows installer (Inno Setup 6)
; Build:  ISCC.exe installer\Pitchform.iss
; Output: build\installer\Pitchform-<version>-Windows-Setup.exe

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifndef PluginDir
  #define PluginDir "..\build\Pitchform_artefacts\Release\VST3\Pitchform.vst3"
#endif

[Setup]
AppId={{3C9E7A15-62D4-4F8B-A1E0-7B5D2C9F4A68}
AppName=Pitchform
AppVersion={#AppVersion}
AppVerName=Pitchform {#AppVersion}
AppPublisher=Pitchform
DefaultDirName={autopf}\Pitchform
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir=..\build\installer
OutputBaseFilename=Pitchform-{#AppVersion}-Windows-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=Pitchform (VST3)
ShowLanguageDialog=auto

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "he"; MessagesFile: "compiler:Languages\Hebrew.isl"

[Messages]
en.FinishedLabel=Pitchform is installed.%n%nOpen Ableton Live. If it doesn't show up under Plug-Ins, go to Options > Preferences > Plug-Ins, turn on "Use VST3 Plug-In System Folders" and click Rescan.
he.FinishedLabel=Pitchform הותקן.%n%nפתחו את אבלטון. אם הוא לא מופיע תחת Plug-Ins, היכנסו ל־Options > Preferences > Plug-Ins, הדליקו את "Use VST3 Plug-In System Folders" ולחצו Rescan.

[Files]
; the plugin itself goes into the standard VST3 folder: C:\Program Files\Common Files\VST3
Source: "{#PluginDir}\*"; DestDir: "{commoncf64}\VST3\Pitchform.vst3"; Flags: recursesubdirs createallsubdirs ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\Pitchform.vst3"
