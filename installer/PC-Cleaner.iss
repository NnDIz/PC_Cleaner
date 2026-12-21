#ifndef AppVersion
  #define AppVersion "1.0.1"
#endif

[Setup]
AppId={{A7B3EAC1-2D77-4D38-9E9B-9B9A6F5C1D42}
AppName=PC Cleaner
AppVersion={#AppVersion}
AppPublisher=NnDIz
DefaultDirName={localappdata}\Programs\PC Cleaner
DefaultGroupName=PC Cleaner
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64
ArchitecturesInstallIn64BitMode=x64
MinVersion=10.0
WizardStyle=modern
Compression=lzma2
SolidCompression=yes
CloseApplications=yes
RestartApplications=no
OutputDir=..\release
OutputBaseFilename=PC-Cleaner-Setup-win-x64
UninstallDisplayName=PC Cleaner
UninstallDisplayIcon={app}\PC_Cleaner.exe

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[Tasks]
Name: "desktopicon"; Description: "Создать ярлык на рабочем столе"; GroupDescription: "Дополнительные задачи:"; Flags: unchecked

[Files]
Source: "..\build\Release\PC_Cleaner.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\Release\WebView2Loader.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\Release\ui\*"; DestDir: "{app}\ui"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "MicrosoftEdgeWebView2Setup.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall

[Icons]
Name: "{autoprograms}\PC Cleaner"; Filename: "{app}\PC_Cleaner.exe"; WorkingDir: "{app}"
Name: "{autodesktop}\PC Cleaner"; Filename: "{app}\PC_Cleaner.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{tmp}\MicrosoftEdgeWebView2Setup.exe"; Parameters: "/silent /install"; StatusMsg: "Установка компонента Microsoft Edge WebView2..."; Flags: waituntilterminated
Filename: "{app}\PC_Cleaner.exe"; Description: "Запустить PC Cleaner"; WorkingDir: "{app}"; Flags: postinstall nowait skipifsilent
