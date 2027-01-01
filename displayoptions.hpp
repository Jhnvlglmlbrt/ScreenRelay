#pragma once
#include <windows.h>
#include "videoarea.hpp"
#include <string>
#include <algorithm>
struct DisplayOptions {
    bool cursor=true, hideTaskbar=false;
    int fps=30, maxHeight=1080;
    RECT crop{};
    int ms() const { return (1000+fps/2)/fps; }
    RECT bounds(RECT screen,RECT work) const {
        auto area=[](RECT r)->videoarea::Rect {return {r.left,r.top,r.right,r.bottom};};
        const auto r=videoarea::select(area(screen),area(work),hideTaskbar,area(crop));
        return {r.left,r.top,r.right,r.bottom};
    }
    bool valid(RECT screen,RECT work) const {
        auto r=bounds(screen,work);
        return r.right-r.left>=64 && r.bottom-r.top>=64;
    }
    bool edit(HINSTANCE instance,HWND parent,RECT screen,RECT work);
};
namespace video_dialog {
struct State {DisplayOptions options; RECT screen, work;};
inline void update(HWND h){
    for(int id=316;id<=319;id++)EnableWindow(GetDlgItem(h,id),IsDlgButtonChecked(h,315)==BST_CHECKED);
}
inline INT_PTR CALLBACK procedure(HWND h,UINT msg,WPARAM wp,LPARAM lp){
    auto* state=reinterpret_cast<State*>(GetWindowLongPtrW(h,DWLP_USER));
    if(msg==WM_INITDIALOG){
        SetWindowLongPtrW(h,DWLP_USER,lp);state=reinterpret_cast<State*>(lp);
        const auto& opt=state->options;
        const int w=state->screen.right-state->screen.left, ht=state->screen.bottom-state->screen.top;
        for(auto item:{L"15 FPS",L"30 FPS",L"60 FPS"})
            SendDlgItemMessageW(h,311,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(item));
        for(auto item:{L"1280 × 720",L"1920 × 1080",L"2560 × 1440"})
            SendDlgItemMessageW(h,312,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(item));
        SendDlgItemMessageW(h,311,CB_SETCURSEL,opt.fps==15?0:opt.fps==60?2:1,0);
        SendDlgItemMessageW(h,312,CB_SETCURSEL,opt.maxHeight==720?0:opt.maxHeight==1440?2:1,0);
        CheckDlgButton(h,313,opt.cursor?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(h,314,opt.hideTaskbar?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(h,315,opt.crop.right?BST_CHECKED:BST_UNCHECKED);
        auto r=opt.crop.right?opt.crop:RECT{0,0,w,ht};
        int id=316;
        for(auto v:{r.left,r.top,r.right-r.left,r.bottom-r.top}){
            SendDlgItemMessageW(h,id,EM_SETLIMITTEXT,5,0);
            SetDlgItemInt(h,id++,v,FALSE);
        }
        auto note=L"Enter pixels from the top left of this "+std::to_wstring(w)+L" × "+std::to_wstring(ht)+L" display. The selected area must be at least 64 × 64.";
        SetDlgItemTextW(h,320,note.c_str());update(h);return TRUE;
    }
    if(!state||msg!=WM_COMMAND)return FALSE;
    if(LOWORD(wp)==315){update(h);return TRUE;}
    if(LOWORD(wp)==IDCANCEL){EndDialog(h,IDCANCEL);return TRUE;}
    if(LOWORD(wp)!=IDOK)return FALSE;
    auto& opt=state->options;
    const auto f=SendDlgItemMessageW(h,311,CB_GETCURSEL,0,0), size=SendDlgItemMessageW(h,312,CB_GETCURSEL,0,0);
    opt.fps=f==0?15:f==2?60:30;
    opt.maxHeight=size==0?720:size==2?1440:1080;
    opt.cursor=IsDlgButtonChecked(h,313)==BST_CHECKED;
    opt.hideTaskbar=IsDlgButtonChecked(h,314)==BST_CHECKED;
    opt.crop={};bool ok=true;
    if(IsDlgButtonChecked(h,315)==BST_CHECKED){
        LONG v[4]{};
        for(int i=0;i<4;i++){
            BOOL parsed=FALSE;
            auto n=GetDlgItemInt(h,316+i,&parsed,FALSE);
            if(!parsed||n>99999)ok=false;
            else v[i]=static_cast<LONG>(n);
        }
        opt.crop={v[0],v[1],v[0]+v[2],v[1]+v[3]};
        if(v[2]<64||v[3]<64)ok=false;
    }
    if(!ok||!opt.valid(state->screen,state->work)){
        MessageBoxW(h,L"Choose a rectangle inside the display with at least 64 × 64 visible pixels.",L"Check capture area",MB_ICONWARNING);
        return TRUE;
    }
    EndDialog(h,IDOK);return TRUE;
}
}
inline bool DisplayOptions::edit(HINSTANCE instance,HWND parent,RECT screen,RECT work){
    video_dialog::State data{*this,screen,work};
    auto result=DialogBoxParamW(instance,MAKEINTRESOURCEW(310),parent,video_dialog::procedure,reinterpret_cast<LPARAM>(&data));
    if(result!=IDOK)return false;
    *this=data.options;
    return true;
}
