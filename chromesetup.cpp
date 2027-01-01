#include "chromesetup.hpp"
#include "identity.hpp"
#include <commctrl.h>
#include <shlobj.h>
#include <string>
#include <cstring>

namespace chromesetup {
namespace {
using Text=std::wstring;
constexpr wchar_t key[]=L"Software\\Google\\Chrome\\NativeMessagingHosts\\com.screenrelay.tab";
constexpr wchar_t title[]=L"ScreenRelay   •   Chrome extension";
constexpr const wchar_t* names[]={
    L"manifest.json",L"worker.js",L"offscreen.html",L"offscreen.js",L"worklet.js",
    L"icon16.png",L"icon32.png",L"icon48.png",L"icon128.png"
};
struct Config {
    Text root,folder,json;
    std::string payload;
    bool ok() const { return !root.empty() && !payload.empty(); }
};
Config settings(){
    PWSTR local=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return {};
    Config c;
    c.root=Text(local)+L"\\ScreenRelay";
    CoTaskMemFree(local);
    c.folder=c.root+L"\\ChromeTab";
    c.json=c.root+L"\\com.screenrelay.tab.json";
    wchar_t mod[32768];
    const auto n=GetModuleFileNameW(nullptr,mod,32768);
    if(!n || n>=32768)return {};
    Text data=LR"({"name":"com.screenrelay.tab","description":"ScreenRelay tab audio","type":"stdio","path":")";
    for(DWORD i=0;i<n;++i){
        if(mod[i]<32)return {};
        if(mod[i]==L'\\'||mod[i]==L'"')data+=L'\\';
        data+=mod[i];
    }
    data+=LR"(","allowed_origins":[")"; data+=tabOrigin; data+=LR"("]})";
    auto count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,data.data(),int(data.size()),nullptr,0,nullptr,nullptr);
    if(count<=0)return {};
    c.payload.resize(count);
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,data.data(),int(data.size()),c.payload.data(),count,nullptr,nullptr))return {};
    return c;
}
Text registered(){
    wchar_t val[32768]={};
    DWORD len=sizeof(val);
    if(RegGetValueW(HKEY_CURRENT_USER,key,nullptr,RRF_RT_REG_SZ,nullptr,val,&len)!=ERROR_SUCCESS)return {};
    return val;
}
bool directory(const Text& path){
    if(CreateDirectoryW(path.c_str(),nullptr))return true;
    const auto a=GetFileAttributesW(path.c_str());
    return a!=INVALID_FILE_ATTRIBUTES && (a&FILE_ATTRIBUTE_DIRECTORY) && !(a&FILE_ATTRIBUTE_REPARSE_POINT);
}
bool writeBytes(const Text& path,const void* bytes,DWORD count){
    const auto tmp=path+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    HANDLE f=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE)return false;
    DWORD sent=0;
    bool wrote=WriteFile(f,bytes,count,&sent,nullptr) && sent==count;
    CloseHandle(f);
    if(wrote && MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
    DeleteFileW(tmp.c_str());return false;
}
bool matches(const Text& path,const void* bytes,DWORD count){
    HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE)return false;
    std::string got(count+1,0);
    DWORD actual=0;
    bool same=ReadFile(f,got.data(),count+1,&actual,nullptr) && actual==count &&
              std::memcmp(got.data(),bytes,count)==0;
    CloseHandle(f);return same;
}
bool unpack(const Config& c,bool write){
    auto module=GetModuleHandleW(nullptr);
    int id=201;
    for(const auto name:names){
        const auto res=FindResourceW(module,MAKEINTRESOURCEW(id++),RT_RCDATA);
        if(!res)return false;
        const DWORD size=SizeofResource(module,res);
        const auto mem=LoadResource(module,res);
        const void* data=mem?LockResource(mem):nullptr;
        if(!size||!data)return false;
        const Text path=c.folder+L"\\"+name;
        if(matches(path,data,size))continue;
        if(!write||!writeBytes(path,data,size))return false;
    }
    return true;
}
bool connect(const Config& c){
    if(!directory(c.root)||!directory(c.folder)||!unpack(c,true)||
       !writeBytes(c.json,c.payload.data(),DWORD(c.payload.size())))return false;
    HKEY h=nullptr;
    if(RegCreateKeyExW(HKEY_CURRENT_USER,key,0,nullptr,0,KEY_SET_VALUE,nullptr,&h,nullptr)!=ERROR_SUCCESS)return false;
    const auto status=RegSetValueExW(h,nullptr,0,REG_SZ,reinterpret_cast<const BYTE*>(c.json.c_str()),
                                    DWORD((c.json.size()+1)*sizeof(wchar_t)));
    RegCloseKey(h);
    return status==ERROR_SUCCESS;
}
bool copyPath(HWND owner,const Text& path){
    auto bytes=(path.size()+1)*sizeof(wchar_t);
    HGLOBAL h=GlobalAlloc(GMEM_MOVEABLE,bytes);
    if(!h)return false;
    auto p=GlobalLock(h);
    if(!p){GlobalFree(h);return false;}
    std::memcpy(p,path.c_str(),bytes);GlobalUnlock(h);
    if(!OpenClipboard(owner)){GlobalFree(h);return false;}
    bool ok=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,h);
    CloseClipboard();
    if(!ok)GlobalFree(h);
    return ok;
}
int dialog(HWND owner,PCWSTR heading,PCWSTR info,const TASKDIALOG_BUTTON* buttons,UINT count){
    TASKDIALOGCONFIG t{};
    t.cbSize=sizeof(t);t.hwndParent=owner;t.pszWindowTitle=title;
    t.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_POSITION_RELATIVE_TO_WINDOW;
    t.pszMainInstruction=heading;t.pszContent=info;t.cButtons=count;t.pButtons=buttons;
    t.nDefaultButton=buttons[0].nButtonID;
    int choice=IDCANCEL;
    if(FAILED(TaskDialogIndirect(&t,&choice,nullptr,nullptr))){
        MessageBoxW(owner,L"Could not open Chrome setup.",title,MB_ICONERROR);
        return IDCANCEL;
    }
    return choice;
}
}
constexpr wchar_t prefs[]=L"Software\\ScreenRelay";
quick::Text saved(){
    wchar_t value[4096]{};
    DWORD len=sizeof(value);
    if(RegGetValueW(HKEY_CURRENT_USER,prefs,L"MovieStartup",RRF_RT_REG_SZ,nullptr,value,&len)!=ERROR_SUCCESS ||
        len<sizeof(wchar_t) || len%sizeof(wchar_t)!=0)return {};
    return Text(value,len/sizeof(wchar_t)-1);
}
bool save(const quick::Text& preset){
    if(preset.size()>4095)return false;
    return RegSetKeyValueW(HKEY_CURRENT_USER,prefs,L"MovieStartup",REG_SZ,preset.c_str(),
        DWORD((preset.size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS;
}
bool ready(){
    const auto c=settings();
    return c.ok() && registered()==c.json && matches(c.json,c.payload.data(),DWORD(c.payload.size())) && unpack(c,false);
}
// Keep a working unpacked extension untouched across native-only upgrades.
// A different EXE path needs the user's confirmation before replacing the
// native host manifest. Do not silently take over another registration.
bool relink(HWND owner){
    const auto c=settings();
    if(!c.ok() || registered()!=c.json || !unpack(c,false))return false;
    const TASKDIALOG_BUTTON buttons[]={{101,L"Connect"},{IDCANCEL,L"Cancel"}};
    const int choice=dialog(owner,L"Connect Chrome to this copy of ScreenRelay?",
        L"The extension files are ready. This updates only the path to ScreenRelay. "
        L"Your video will keep playing in its current tab.",buttons,2);
    if(choice!=101)return false;
    if(registered()!=c.json || !directory(c.root) || !unpack(c,false) ||
       !writeBytes(c.json,c.payload.data(),DWORD(c.payload.size())) || !ready()){
        MessageBoxW(owner,L"Could not update the path. Open “Extension…” and click “Connect”.",title,MB_ICONWARNING);
        return false;
    }
    return true;
}
bool configure(HWND owner){
    const auto c=settings();
    if(!c.ok()){MessageBoxW(owner,L"Could not locate ScreenRelay or your Windows profile.",title,MB_ICONERROR);return false;}
    const auto old=registered();
    if(!old.empty()&&old!=c.json){
        MessageBoxW(owner,L"Another app has registered com.screenrelay.tab in Windows. ScreenRelay left that registration unchanged.",title,MB_ICONWARNING);
        return false;
    }
    const TASKDIALOG_BUTTON buttons[]={{101,L"Connect"},{IDCANCEL,L"Cancel"},{102,L"Disconnect"}};
#ifdef SCREENRELAY_DOCS
    // Hide the local account name in screenshots. Installation still uses c.folder.
    const Text displayPath=L"%LOCALAPPDATA%\\ScreenRelay\\ChromeTab";
#else
    const Text& displayPath=c.folder;
#endif
    Text info=L"ScreenRelay will unpack the extension here\n"+displayPath+
        L"\n\nIt will register this EXE in the Windows registry for your account so Chrome can connect locally. If you move the EXE, click “Connect” again.\n\n"
        L"Load the extension in your usual Chrome profile. No administrator access is required.";
    const int choice=dialog(owner,L"Connect Chrome to ScreenRelay?",info.c_str(),buttons,old.empty()?2:3);
    if(choice==102){
        if(registered()!=c.json||RegDeleteKeyValueW(HKEY_CURRENT_USER,key,nullptr)!=ERROR_SUCCESS){
            MessageBoxW(owner,L"Could not remove the Chrome connection from the registry.",title,MB_ICONWARNING);return false;
        }
        RegDeleteKeyW(HKEY_CURRENT_USER,key);
        DeleteFileW(c.json.c_str());
        RegDeleteKeyValueW(HKEY_CURRENT_USER,prefs,L"MovieStartup");
        MessageBoxW(owner,L"Disconnected. Remove ScreenRelay from chrome://extensions. You can then delete %LOCALAPPDATA%\\ScreenRelay\\ChromeTab.",title,MB_ICONINFORMATION);
        return false;
    }
    if(choice!=101)return false;
    if(!connect(c)||!ready()){
        MessageBoxW(owner,L"Could not set up the extension. Check your write access to %LOCALAPPDATA%\\ScreenRelay and your Windows user registry.",title,MB_ICONWARNING);
        return false;
    }
    info=L"1. Open chrome://extensions and turn on Developer mode.\n\n"
         L"2. If ScreenRelay is already installed, click Reload on its card. Otherwise, click “Load unpacked”, paste this path and click “Select Folder”.\n\n"+displayPath+
         L"\n\n3. In ScreenRelay, select “One Chrome tab” and click “Open LIVE”. Press Ctrl+Shift+Y in the video tab.\n\n"
         L"If the shortcut is taken, choose another at chrome://extensions/shortcuts.";
    const TASKDIALOG_BUTTON done[]={{103,L"Copy path"},{IDOK,L"Close"}};
    if(dialog(owner,L"Load ScreenRelay in Chrome",info.c_str(),done,2)==103&&!copyPath(owner,c.folder))
        MessageBoxW(owner,displayPath.c_str(),L"Could not copy the path",MB_ICONWARNING);
    return true;
}
}
