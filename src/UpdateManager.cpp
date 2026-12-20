#include "UpdateManager.h"
#include <windows.h>
#include <winhttp.h>
#include <urlmon.h>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "urlmon.lib")

namespace {
std::wstring Wide(const std::string& s) {
    if (s.empty()) return {};
    int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,nullptr,0);
    std::wstring r(n,L'\0');
    MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,r.data(),n);
    if (!r.empty()) r.pop_back();
    return r;
}
std::string JsonString(const std::string& j,const std::string& key) {
    std::regex re("\""+key+"\"\\s*:\\s*\"((?:\\\\.|[^\"])*)\"");
    std::smatch m; return std::regex_search(j,m,re)?m[1].str():"";
}
std::string Escape(const std::string& s) {
    std::string r; for(char c:s){if(c=='"'||c=='\\')r+='\\';if(c=='\n'){r+="\\n";continue;}if(c!='\r')r+=c;}return r;
}
bool IsNewer(std::string a,std::string b) {
    if(!a.empty()&&(a[0]=='v'||a[0]=='V'))a.erase(0,1);
    if(!b.empty()&&(b[0]=='v'||b[0]=='V'))b.erase(0,1);
    std::stringstream x(a),y(b); std::string p,q;
    for(int i=0;i<3;i++){int n=0,m=0;if(std::getline(x,p,'.'))try{n=std::stoi(p);}catch(...){} if(std::getline(y,q,'.'))try{m=std::stoi(q);}catch(...){} if(n!=m)return n>m;}return false;
}
bool GetLatest(std::string& out) {
    HINTERNET s=WinHttpOpen(L"PC-Cleaner-Updater/1.0",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0);
    if(!s)return false;
    HINTERNET c=WinHttpConnect(s,L"api.github.com",INTERNET_DEFAULT_HTTPS_PORT,0);
    HINTERNET r=c?WinHttpOpenRequest(c,L"GET",L"/repos/NnDIz/PC_Cleaner/releases/latest",nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE):nullptr;
    bool ok=false;
    if(r&&WinHttpSendRequest(r,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0)&&WinHttpReceiveResponse(r,nullptr)){
        DWORD status=0,size=sizeof(status);WinHttpQueryHeaders(r,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX);
        if(status==200){DWORD avail=0;do{avail=0;if(!WinHttpQueryDataAvailable(r,&avail)||!avail)break;std::string b(avail,'\0');DWORD read=0;if(!WinHttpReadData(r,b.data(),avail,&read))break;b.resize(read);out+=b;}while(avail);ok=true;}
    }
    if(r)WinHttpCloseHandle(r);if(c)WinHttpCloseHandle(c);WinHttpCloseHandle(s);return ok;
}
}
std::string CheckForUpdatesJson() {
    std::string j;if(!GetLatest(j))return R"({"type":"updateCheckError","message":"Не удалось связаться с GitHub. Проверьте интернет."})";
    auto tag=JsonString(j,"tag_name"),notes=JsonString(j,"body"),page=JsonString(j,"html_url");
    if(tag.empty())return R"({"type":"updateCheckError","message":"Пока нет опубликованных релизов. Сначала опубликуйте v1.0.0."})";
    std::regex asset("\"browser_download_url\"\\s*:\\s*\"(https://github\\.com/NnDIz/PC_Cleaner/releases/download/[^\"]*PC-Cleaner-win-x64\\.zip)\"");
    std::smatch m;if(!std::regex_search(j,m,asset))return R"({"type":"updateCheckError","message":"В релизе отсутствует пакет обновления."})";
    if(!IsNewer(tag,PC_CLEANER_VERSION))return "{\"type\":\"updateUpToDate\",\"version\":\""+std::string(PC_CLEANER_VERSION)+"\"}";
    return "{\"type\":\"updateAvailable\",\"version\":\""+Escape(tag)+"\",\"notes\":\""+Escape(notes)+"\",\"url\":\""+Escape(m[1].str())+"\",\"releaseUrl\":\""+Escape(page)+"\"}";
}
bool DownloadAndInstallUpdate(const std::string& url,HWND window) {
    const std::string prefix="https://github.com/NnDIz/PC_Cleaner/releases/download/";
    if(url.rfind(prefix,0)!=0||url.find("PC-Cleaner-win-x64.zip")==std::string::npos)return false;
    wchar_t temp[MAX_PATH]{},exe[MAX_PATH]{};if(!GetTempPathW(MAX_PATH,temp)||!GetModuleFileNameW(nullptr,exe,MAX_PATH))return false;
    auto zip=std::filesystem::path(temp)/L"PC-Cleaner-update.zip";
    if(FAILED(URLDownloadToFileW(nullptr,Wide(url).c_str(),zip.c_str(),0,nullptr)))return false;
    auto script=std::filesystem::path(temp)/L"pc-cleaner-update.ps1";
    auto dir=std::filesystem::path(exe).parent_path();
    std::wofstream ps(script);if(!ps)return false;
    ps<<L"$ErrorActionPreference='Stop'\nWait-Process -Id "<<GetCurrentProcessId()<<L"\nExpand-Archive -LiteralPath '"<<zip.wstring()<<L"' -DestinationPath '"<<dir.wstring()<<L"' -Force\nStart-Process -FilePath '"<<exe<<L"'\nRemove-Item -LiteralPath '"<<zip.wstring()<<L"' -Force -ErrorAction SilentlyContinue\n";
    ps.close();
    std::wstring cmd=L"powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \""+script.wstring()+L"\"";
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    if(!CreateProcessW(nullptr,cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi))return false;
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);PostMessageW(window,WM_CLOSE,0,0);return true;
}
