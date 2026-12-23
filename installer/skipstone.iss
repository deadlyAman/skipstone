; Windows installer for Skipstone.  Build the Release VST3 first, then:  ISCC installer\skipstone.iss
#ifndef AppVer
  #define AppVer "1.1.0"
#endif

[Setup]
AppId={{7E2B9C41-5D0A-4F6E-9B3C-2A8D51C7E604}
AppName=Skipstone
AppVersion={#AppVer}
AppPublisher=deadlyAman
DefaultDirName={autocf64}\VST3\Skipstone.vst3
UninstallFilesDir={autopf64}\deadlyAman\Skipstone
DisableDirPage=yes
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
OutputDir=..\dist
OutputBaseFilename=Skipstone-{#AppVer}-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Files]
Source: "..\build\Skipstone_artefacts\Release\VST3\Skipstone.vst3\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Messages]
FinishedLabel=Skipstone is installed. In FL Studio: Options, Manage plugins, Find installed plugins.
