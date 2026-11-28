; SMPL-CLIP Windows installer (Inno Setup 6).
; Installs the VST3 bundle to C:\Program Files\Common Files\VST3, the standard VST3 folder.
; Build: ISCC.exe /DAppVersion=0.1.0 plugin\installer\SMPL-CLIP.iss

#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif

[Setup]
AppId={{916A062C-58B4-4F72-95FB-CFAEF75BD44F}
AppName=SMPL-CLIP
AppVersion={#AppVersion}
AppVerName=SMPL-CLIP {#AppVersion}
AppPublisher=SMPL
DefaultDirName={commoncf64}\VST3\SMPL-CLIP.vst3
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
; keep the uninstaller out of the plugin bundle so hosts never see it
UninstallFilesDir={commonappdata}\SMPL\SMPL-CLIP
UninstallDisplayName=SMPL-CLIP VST3
OutputDir=..\build\installer
OutputBaseFilename=SMPL-CLIP-Setup-{#AppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Messages]
WelcomeLabel2=This will install the SMPL-CLIP VST3 plug-in into:%n%nC:\Program Files\Common Files\VST3%n%nClose your DAW before continuing, then rescan plug-ins after installing.

[Files]
Source: "..\build\SMPLCLIP_artefacts\Release\VST3\SMPL-CLIP.vst3\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[UninstallDelete]
Type: filesandordirs; Name: "{app}"
